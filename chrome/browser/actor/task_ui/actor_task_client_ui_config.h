// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TASK_UI_ACTOR_TASK_CLIENT_UI_CONFIG_H_
#define CHROME_BROWSER_ACTOR_TASK_UI_ACTOR_TASK_CLIENT_UI_CONFIG_H_

#include <optional>
#include <string_view>

#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"

namespace actor {

// Canonical client IDs configured in Chrome. These match the opaque client
// identifier strings attached to `ActorTaskUiModel::TaskView` (currently
// `TaskView::caller_id`).
inline constexpr char kGeminiClientId[] = "gemini";
inline constexpr char kPasswordChangeClientId[] = "password_change";

// Presentation and control-mask configuration for one client of the actor task
// UI.
//
// Surfaces (side panel, entry point, notifications, task list) look up a task's
// client here so branding, localized copy IDs, and permitted controls live in
// one place rather than branching on client IDs across surfaces. Unknown or
// empty client IDs always resolve to a neutral Chrome default.
struct ActorTaskClientUiConfig {
  // Visual icon rendered next to a client's tasks. Every client has an icon so
  // surfaces always attribute tasks; each surface maps this token to its own
  // vector or WebUI asset.
  enum class Icon {
    kChrome,
    kGemini,
    kPasswordManager,
  };

  // Semantic brand color theme for headers and accents. Surfaces resolve this
  // through ColorProvider or WebUI CSS variables so light, dark, and custom
  // themes work without hardcoded colors.
  enum class BrandTheme {
    // Standard Chrome neutral surface styling without a client-specific brand
    // accent.
    kNeutral,
    kGemini,
  };

  // Identifies this client in UMA histograms.
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(ActorTaskUiClient)
  enum class MetricId {
    kUnknown = 0,
    kGemini = 1,
    kPasswordChange = 2,
    kMaxValue = kPasswordChange,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/actor/enums.xml:ActorTaskUiClient)

  // Returns the configured entry for `client_id`, or the neutral Chrome default
  // entry when `client_id` is empty or unrecognized.
  static const ActorTaskClientUiConfig& ForClient(std::string_view client_id);

  // Canonical client ID, or empty for the neutral default entry.
  std::string_view id;
  // GRD string ID for the client's localized display name, resolved via
  // `l10n_util::GetStringUTF16()`.
  int display_name_id = 0;
  // Client icon token (always present).
  Icon icon = Icon::kChrome;
  // Semantic brand theme token.
  BrandTheme brand_theme = BrandTheme::kNeutral;
  // Tooltip GRD string ID for the optional parent-task link-out button (for
  // example, "Open in Gemini"). Unset when the client has no parent-task link.
  std::optional<int> parent_task_link_tooltip_id;
  // Mask of controls this client permits surfaces to offer.
  // `ActorTaskUiModelImpl` enforces this mask via `base::Intersection()` when
  // computing `TaskView::allowed_controls`, so UI surfaces read
  // `TaskView::allowed_controls` directly without re-filtering.
  ActorTaskUiModel::Controls allowed_controls = {
      ActorTaskUiModel::Control::kStop};
  // Whether Chrome's actor task UI surfaces render and answer structured
  // inline `UserRequest` prompts for this client. False when the client's own
  // surface collects user answers (for example, Gemini).
  bool uses_chrome_user_request_ui = true;
  // Stable UMA enum bucket for this client (`kUnknown` for the neutral
  // default entry).
  MetricId metric_id = MetricId::kUnknown;
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TASK_UI_ACTOR_TASK_CLIENT_UI_CONFIG_H_
