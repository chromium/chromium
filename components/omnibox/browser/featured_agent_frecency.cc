// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/browser/featured_agent_frecency.h"

#include <cmath>
#include <optional>
#include <string>
#include <string_view>

#include "base/json/values_util.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/omnibox/browser/omnibox_pref_names.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_starter_pack_data.h"

namespace omnibox {
namespace {

using template_url_starter_pack_data::StarterPackId;

constexpr char kStarterPackKeyPrefix[] = "starter_pack:";
constexpr char kExtensionKeyPrefix[] = "extension:";
constexpr char kScoreKey[] = "score";
constexpr char kLastUsedKey[] = "last_used";

std::string GetExtensionUsageKey(std::string_view extension_id) {
  return base::StrCat({kExtensionKeyPrefix, extension_id});
}

std::optional<std::string> GetUsageKey(const TemplateURL& template_url) {
  // Keep in sync with the starter packs pooled in
  // `FeaturedSearchProvider::AddFeaturedKeywordMatches()`; any omitted starter
  // pack silently scores 0.0.
  if (template_url.starter_pack_id() == StarterPackId::kGemini) {
    return base::StrCat(
        {kStarterPackKeyPrefix, base::NumberToString(static_cast<int>(
                                    template_url.starter_pack_id()))});
  }
  if (template_url.type() == TemplateURL::OMNIBOX_API_EXTENSION &&
      template_url.is_agent_extension() &&
      !template_url.GetExtensionId().empty()) {
    return GetExtensionUsageKey(template_url.GetExtensionId());
  }
  return std::nullopt;
}

double ComputeDecayedScore(const base::DictValue& usage,
                           std::string_view key,
                           base::Time now) {
  const base::DictValue* entry = usage.FindDict(key);
  if (!entry) {
    return 0.0;
  }
  const std::optional<double> score = entry->FindDouble(kScoreKey);
  const std::optional<base::Time> last_used =
      base::ValueToTime(entry->Find(kLastUsedKey));
  if (!score || !std::isfinite(*score) || *score <= 0.0 || !last_used ||
      last_used->is_null() || last_used->is_inf()) {
    return 0.0;
  }
  // Matches `HUPScoringParams::ScoreBuckets::HalfLifeTimeDecay()`: skip decay
  // when `half_life_days <= 0` or `elapsed <= 0` (backward clock skew).
  const int half_life_days = kFeaturedAgentFrecencyHalfLifeDays.Get();
  const base::TimeDelta elapsed = now - *last_used;
  if (half_life_days <= 0 || elapsed <= base::TimeDelta()) {
    return *score;
  }
  const double half_life_seconds =
      static_cast<double>(half_life_days) * base::Days(1).InSecondsF();
  const double decayed =
      *score * std::pow(2.0, -elapsed.InSecondsF() / half_life_seconds);
  return std::isfinite(decayed) && decayed > 0.0 ? decayed : 0.0;
}

void RecordUsage(PrefService& prefs,
                 const TemplateURL& template_url,
                 base::Time now) {
  const std::optional<std::string> key = GetUsageKey(template_url);
  if (!key) {
    return;
  }
  const double new_score =
      ComputeDecayedScore(prefs.GetDict(kFeaturedAgentUsage), *key, now) + 1.0;
  ScopedDictPrefUpdate(&prefs, kFeaturedAgentUsage)
      ->Set(*key, base::DictValue()
                      .Set(kScoreKey, new_score)
                      .Set(kLastUsedKey, base::TimeToValue(now)));
}

}  // namespace

double GetFeaturedAgentFrecencyScore(const PrefService& prefs,
                                     const TemplateURL& template_url,
                                     base::Time now) {
  const std::optional<std::string> key = GetUsageKey(template_url);
  return key ? ComputeDecayedScore(prefs.GetDict(kFeaturedAgentUsage), *key,
                                   now)
             : 0.0;
}

void RemoveFeaturedAgentExtensionUsage(PrefService& prefs,
                                       std::string_view extension_id) {
  if (extension_id.empty()) {
    return;
  }
  const std::string key = GetExtensionUsageKey(extension_id);
  if (prefs.GetDict(kFeaturedAgentUsage).contains(key)) {
    ScopedDictPrefUpdate(&prefs, kFeaturedAgentUsage)->Remove(key);
  }
}

void RecordFeaturedAgentUsageForTesting(PrefService& prefs,
                                        const TemplateURL& template_url,
                                        base::Time now) {
  RecordUsage(prefs, template_url, now);
}

}  // namespace omnibox
