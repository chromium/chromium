// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/language/core/browser/ulp_metrics_logger.h"

#include <algorithm>
#include <optional>
#include <string_view>

#include "base/i18n/language_tag.h"
#include "base/i18n/tag_converters.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/metrics/metrics_hashes.h"
#include "ui/base/l10n/l10n_util.h"

namespace language {
namespace {

bool HasBaseLanguageMatch(
    const base::i18n::LanguageTag& language,
    const std::vector<base::i18n::LanguageTag>& compare_languages) {
  const std::string_view base_language = language.language_subtag();
  return std::ranges::any_of(
      compare_languages,
      [base_language](const base::i18n::LanguageTag& compare_language) {
        return base_language == compare_language.language_subtag();
      });
}

}  // namespace

void ULPMetricsLogger::RecordInitiationLanguageCount(int count) {
  UMA_HISTOGRAM_COUNTS_100(kInitiationLanguageCountHistogram, count);
}

void ULPMetricsLogger::RecordInitiationUILanguageInULP(
    ULPLanguageStatus status) {
  UMA_HISTOGRAM_ENUMERATION(kInitiationUILanguageInULPHistogram, status);
}

void ULPMetricsLogger::RecordInitiationTranslateTargetInULP(
    ULPLanguageStatus status) {
  UMA_HISTOGRAM_ENUMERATION(kInitiationTranslateTargetInULPHistogram, status);
}

void ULPMetricsLogger::RecordInitiationTopAcceptLanguageInULP(
    ULPLanguageStatus status) {
  UMA_HISTOGRAM_ENUMERATION(kInitiationTopAcceptLanguageInULPHistogram, status);
}

void ULPMetricsLogger::RecordInitiationAcceptLanguagesULPOverlap(
    int overlap_ratio_percent) {
  UMA_HISTOGRAM_PERCENTAGE(kInitiationAcceptLanguagesULPOverlapHistogram,
                           overlap_ratio_percent);
}

void ULPMetricsLogger::RecordInitiationNeverLanguagesMissingFromULP(
    const std::vector<std::string>& never_languages) {
  for (const auto& language : never_languages) {
    base::UmaHistogramSparse(kInitiationNeverLanguagesMissingFromULP,
                             base::HashMetricName(language));
  }
}

void ULPMetricsLogger::RecordInitiationNeverLanguagesMissingFromULPCount(
    int count) {
  UMA_HISTOGRAM_COUNTS_100(kInitiationNeverLanguagesMissingFromULPCount, count);
}

void ULPMetricsLogger::RecordInitiationAcceptLanguagesPageLanguageOverlap(
    int overlap_ratio) {
  UMA_HISTOGRAM_PERCENTAGE(
      kInitiationAcceptLanguagesPageLanguageOverlapHistogram, overlap_ratio);
}
void ULPMetricsLogger::RecordInitiationPageLanguagesMissingFromULP(
    const std::vector<std::string>& page_languages) {
  for (const auto& language : page_languages) {
    base::UmaHistogramSparse(kInitiationPageLanguagesMissingFromULPHistogram,
                             base::HashMetricName(language));
  }
}
void ULPMetricsLogger::RecordInitiationPageLanguagesMissingFromULPCount(
    int count) {
  UMA_HISTOGRAM_COUNTS_100(kInitiationPageLanguagesMissingFromULPCountHistogram,
                           count);
}

ULPLanguageStatus ULPMetricsLogger::DetermineLanguageStatus(
    const base::i18n::LanguageTag& language,
    const std::vector<base::i18n::LanguageTag>& ulp_languages) {
  if (language.IsUndefined()) {
    return ULPLanguageStatus::kLanguageEmpty;
  }

  // Search for exact match of language in ulp_languages (e.g. pt-BR != pt-MZ).
  auto exact_match = std::ranges::find(ulp_languages, language);
  if (exact_match != ulp_languages.end()) {
    return exact_match == ulp_languages.begin()
               ? ULPLanguageStatus::kTopULPLanguageExactMatch
               : ULPLanguageStatus::kNonTopULPLanguageExactMatch;
  }

  // Now search for a base language match (e.g pt-BR == pt-MZ).
  const std::string_view base_language = language.language_subtag();
  auto base_match = std::ranges::find_if(
      ulp_languages,
      [base_language](const base::i18n::LanguageTag& ulp_language) {
        return base_language == ulp_language.language_subtag();
      });
  if (base_match != ulp_languages.end()) {
    return base_match == ulp_languages.begin()
               ? ULPLanguageStatus::kTopULPLanguageBaseMatch
               : ULPLanguageStatus::kNonTopULPLanguageBaseMatch;
  }
  return ULPLanguageStatus::kLanguageNotInULP;
}

ULPLanguageStatus ULPMetricsLogger::DetermineLanguageStatus(
    const std::string& language,
    const std::vector<base::i18n::LanguageTag>& ulp_languages) {
  if (language.empty()) {
    return ULPLanguageStatus::kLanguageEmpty;
  }

  std::optional<base::i18n::LanguageTag> lang_tag =
      base::i18n::GetLanguageTagFromString(language);
  if (!lang_tag) {
    return ULPLanguageStatus::kLanguageNotInULP;
  }
  return DetermineLanguageStatus(*lang_tag, ulp_languages);
}

int ULPMetricsLogger::LanguagesOverlapRatio(
    base::span<const base::i18n::LanguageTag> accept_languages,
    const std::vector<base::i18n::LanguageTag>& ulp_languages) {
  if (accept_languages.empty()) {
    return 0;
  }

  int num_overlap_languages = 0;
  for (const base::i18n::LanguageTag& language : accept_languages) {
    // Search for base matches of language (e.g. pt-BR == pt-MZ).
    if (HasBaseLanguageMatch(language, ulp_languages)) {
      ++num_overlap_languages;
    }
  }
  return (100 * num_overlap_languages) / accept_languages.size();
}

int ULPMetricsLogger::LanguagesOverlapRatio(
    const std::vector<std::string>& languages,
    const std::vector<base::i18n::LanguageTag>& compare_languages) {
  if (languages.empty()) {
    return 0;
  }

  int num_overlap_languages = 0;
  for (const std::string& language : languages) {
    std::optional<base::i18n::LanguageTag> lang_tag =
        base::i18n::GetLanguageTagFromString(language);
    if (!lang_tag) {
      continue;
    }
    // Search for base matches of language (e.g. pt-BR == pt-MZ).
    if (HasBaseLanguageMatch(*lang_tag, compare_languages)) {
      ++num_overlap_languages;
    }
  }
  return (100 * num_overlap_languages) / languages.size();
}

std::vector<std::string> ULPMetricsLogger::RemoveULPLanguages(
    const std::vector<std::string>& languages,
    const std::vector<base::i18n::LanguageTag>& ulp_languages) {
  std::vector<std::string> filtered_languages;

  for (const auto& language : languages) {
    std::optional<base::i18n::LanguageTag> lang_tag =
        base::i18n::GetLanguageTagFromString(language);
    if (!lang_tag) {
      filtered_languages.push_back(language);
      continue;
    }
    // Only add languages that do not have a ULP base language match.
    if (!HasBaseLanguageMatch(*lang_tag, ulp_languages)) {
      filtered_languages.push_back(language);
    }
  }
  return filtered_languages;
}
}  // namespace language
