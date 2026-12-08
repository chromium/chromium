// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/game_dashboard/test_game_dashboard_delegate.h"

#include "services/metrics/public/cpp/ukm_source_id.h"

namespace ash {

TestGameDashboardDelegate::TestGameDashboardDelegate() = default;

TestGameDashboardDelegate::~TestGameDashboardDelegate() = default;

void TestGameDashboardDelegate::GetIsGame(const std::string& app_id,
                                          IsGameCallback callback) {
  std::move(callback).Run(app_id == kGameAppId);
}

std::string TestGameDashboardDelegate::GetArcAppName(
    const std::string& app_id) const {
  return std::string();
}

void TestGameDashboardDelegate::RecordGameWindowOpenedEvent(
    aura::Window* window) {}

void TestGameDashboardDelegate::ShowResizeToggleMenu(aura::Window* window) {}

ukm::SourceId TestGameDashboardDelegate::GetUkmSourceId(
    const std::string& app_id) {
  return ukm_source_id_;
}

void TestGameDashboardDelegate::RemoveUkmSourceId(ukm::SourceId source_id) {
  if (source_id == ukm::kInvalidSourceId) {
    return;
  }
  removed_ukm_source_ids_.push_back(source_id);
}

}  // namespace ash
