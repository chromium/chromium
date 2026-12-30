// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/task_ui/actor_task_client_ui_config.h"

#include <optional>

#include "base/containers/enum_set.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

namespace actor {
namespace {

using Control = ActorTaskUiModel::Control;
using Controls = ActorTaskUiModel::Controls;

TEST(ActorTaskClientUiConfigTest, UnknownAndEmptyClientsReturnNeutralDefault) {
  const ActorTaskClientUiConfig& default_config =
      ActorTaskClientUiConfig::ForClient("");
  EXPECT_TRUE(default_config.id.empty());
  EXPECT_EQ(default_config.display_name_id, IDS_SHORT_PRODUCT_NAME);
  EXPECT_EQ(default_config.icon, ActorTaskClientUiConfig::Icon::kChrome);
  EXPECT_EQ(default_config.brand_theme,
            ActorTaskClientUiConfig::BrandTheme::kNeutral);
  EXPECT_FALSE(default_config.parent_task_link_tooltip_id.has_value());
  EXPECT_EQ(default_config.allowed_controls, Controls({Control::kStop}));
  EXPECT_TRUE(default_config.uses_chrome_user_request_ui);
  EXPECT_EQ(default_config.metric_id,
            ActorTaskClientUiConfig::MetricId::kUnknown);
  EXPECT_FALSE(
      l10n_util::GetStringUTF16(default_config.display_name_id).empty());

  // Empty, unknown, case-mismatched, and padded IDs all resolve to the same
  // neutral Chrome default entry.
  EXPECT_EQ(&ActorTaskClientUiConfig::ForClient("unknown_client"),
            &default_config);
  EXPECT_EQ(&ActorTaskClientUiConfig::ForClient("GEMINI"), &default_config);
  EXPECT_EQ(&ActorTaskClientUiConfig::ForClient(" gemini "), &default_config);
}

TEST(ActorTaskClientUiConfigTest, GeminiClientConfigAndParentLink) {
  const ActorTaskClientUiConfig& gemini =
      ActorTaskClientUiConfig::ForClient(kGeminiClientId);
  EXPECT_EQ(gemini.id, kGeminiClientId);
  EXPECT_EQ(gemini.display_name_id, IDS_ACTOR_TASK_CLIENT_GEMINI_NAME);
  EXPECT_EQ(gemini.icon, ActorTaskClientUiConfig::Icon::kGemini);
  EXPECT_EQ(gemini.brand_theme, ActorTaskClientUiConfig::BrandTheme::kGemini);
  ASSERT_TRUE(gemini.parent_task_link_tooltip_id.has_value());
  EXPECT_EQ(*gemini.parent_task_link_tooltip_id,
            IDS_ACTOR_TASK_CLIENT_GEMINI_OPEN_PARENT_TOOLTIP);
  EXPECT_FALSE(l10n_util::GetStringUTF16(gemini.display_name_id).empty());
  EXPECT_FALSE(
      l10n_util::GetStringUTF16(*gemini.parent_task_link_tooltip_id).empty());
  EXPECT_EQ(gemini.allowed_controls, Controls::All());
  EXPECT_FALSE(gemini.uses_chrome_user_request_ui);
  EXPECT_EQ(gemini.metric_id, ActorTaskClientUiConfig::MetricId::kGemini);
}

TEST(ActorTaskClientUiConfigTest, PasswordChangeClientRestrictsControls) {
  const ActorTaskClientUiConfig& pwd =
      ActorTaskClientUiConfig::ForClient(kPasswordChangeClientId);
  EXPECT_EQ(pwd.id, kPasswordChangeClientId);
  EXPECT_EQ(pwd.display_name_id, IDS_PASSWORD_MANAGER_BRAND_NAME);
  EXPECT_EQ(pwd.icon, ActorTaskClientUiConfig::Icon::kPasswordManager);
  EXPECT_EQ(pwd.brand_theme, ActorTaskClientUiConfig::BrandTheme::kNeutral);
  EXPECT_FALSE(pwd.parent_task_link_tooltip_id.has_value());
  EXPECT_EQ(pwd.allowed_controls, Controls({Control::kStop}));
  EXPECT_TRUE(pwd.uses_chrome_user_request_ui);
  EXPECT_EQ(pwd.metric_id, ActorTaskClientUiConfig::MetricId::kPasswordChange);
  EXPECT_FALSE(l10n_util::GetStringUTF16(pwd.display_name_id).empty());
}

}  // namespace
}  // namespace actor
