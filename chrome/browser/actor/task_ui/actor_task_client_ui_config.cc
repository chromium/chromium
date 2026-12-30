// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/task_ui/actor_task_client_ui_config.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <string_view>
#include <utility>

#include "base/containers/enum_set.h"
#include "base/containers/fixed_flat_map.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"

namespace actor {

namespace {

using Control = ActorTaskUiModel::Control;
using Controls = ActorTaskUiModel::Controls;

// Neutral Chrome fallback returned when a task has no client ID or an
// unrecognized one (for example, an unbound transport task or a newer
// server-side client running against an older Chrome milestone). Defaults
// conservatively to Stop-only controls so version-skewed or Stop-only clients
// never expose unsupported Pause/TakeOver/Resume controls while still letting
// every UI surface render and stop the task without null-handling logic.
// `uses_chrome_user_request_ui` is intentionally true here as an interim
// default while non-Gemini clients resolve to this fallback config.
constexpr ActorTaskClientUiConfig kDefaultClientUiConfig = {
    .id = "",
    .display_name_id = IDS_SHORT_PRODUCT_NAME,
    .icon = ActorTaskClientUiConfig::Icon::kChrome,
    .brand_theme = ActorTaskClientUiConfig::BrandTheme::kNeutral,
    .allowed_controls = {Control::kStop},
    .uses_chrome_user_request_ui = true,
    .metric_id = ActorTaskClientUiConfig::MetricId::kUnknown,
};

consteval std::pair<std::string_view, ActorTaskClientUiConfig> MakeEntry(
    ActorTaskClientUiConfig config) {
  return {config.id, config};
}

constexpr auto kClientUiConfigs =
    base::MakeFixedFlatMap<std::string_view, ActorTaskClientUiConfig>({
        MakeEntry({
            .id = kGeminiClientId,
            .display_name_id = IDS_ACTOR_TASK_CLIENT_GEMINI_NAME,
            .icon = ActorTaskClientUiConfig::Icon::kGemini,
            .brand_theme = ActorTaskClientUiConfig::BrandTheme::kGemini,
            .parent_task_link_tooltip_id =
                IDS_ACTOR_TASK_CLIENT_GEMINI_OPEN_PARENT_TOOLTIP,
            .allowed_controls = Controls::All(),
            .uses_chrome_user_request_ui = false,
            .metric_id = ActorTaskClientUiConfig::MetricId::kGemini,
        }),
        MakeEntry({
            .id = kPasswordChangeClientId,
            .display_name_id = IDS_PASSWORD_MANAGER_BRAND_NAME,
            .icon = ActorTaskClientUiConfig::Icon::kPasswordManager,
            .brand_theme = ActorTaskClientUiConfig::BrandTheme::kNeutral,
            .allowed_controls = {Control::kStop},
            .metric_id = ActorTaskClientUiConfig::MetricId::kPasswordChange,
        }),
    });

consteval bool HasValidFields(const ActorTaskClientUiConfig& config) {
  return config.display_name_id > 0 &&
         (!config.parent_task_link_tooltip_id.has_value() ||
          *config.parent_task_link_tooltip_id > 0) &&
         config.allowed_controls.Has(Control::kStop);
}

consteval bool HasUniqueMetricIds() {
  for (auto it = kClientUiConfigs.begin(); it != kClientUiConfigs.end(); ++it) {
    if (std::ranges::any_of(std::next(it), kClientUiConfigs.end(),
                            [id = it->second.metric_id](const auto& other) {
                              return other.second.metric_id == id;
                            })) {
      return false;
    }
  }
  return true;
}

static_assert(kDefaultClientUiConfig.id.empty() &&
              kDefaultClientUiConfig.metric_id ==
                  ActorTaskClientUiConfig::MetricId::kUnknown &&
              HasValidFields(kDefaultClientUiConfig));
static_assert(std::ranges::all_of(kClientUiConfigs, [](const auto& entry) {
  const auto& [client_id, config] = entry;
  return !client_id.empty() && client_id == config.id &&
         config.metric_id != ActorTaskClientUiConfig::MetricId::kUnknown &&
         HasValidFields(config);
}));
static_assert(HasUniqueMetricIds());

}  // namespace

// static
const ActorTaskClientUiConfig& ActorTaskClientUiConfig::ForClient(
    std::string_view client_id) {
  const auto it = kClientUiConfigs.find(client_id);
  return it != kClientUiConfigs.end() ? it->second : kDefaultClientUiConfig;
}

}  // namespace actor
