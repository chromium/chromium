// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ASH_GAME_DASHBOARD_TEST_GAME_DASHBOARD_DELEGATE_H_
#define ASH_GAME_DASHBOARD_TEST_GAME_DASHBOARD_DELEGATE_H_

#include <vector>

#include "ash/game_dashboard/game_dashboard_delegate.h"
#include "services/metrics/public/cpp/ukm_source_id.h"

namespace ash {

class TestGameDashboardDelegate : public GameDashboardDelegate {
 public:
  static constexpr char kGameAppId[] = "gameAppId";
  static constexpr char kAllowlistedAppId[] =
      "gihmggjjlnjaldngedmnegjmhccccahg";
  static constexpr char kOtherAppId[] = "otherAppId";

  TestGameDashboardDelegate();
  TestGameDashboardDelegate(const TestGameDashboardDelegate&) = delete;
  TestGameDashboardDelegate& operator=(const TestGameDashboardDelegate&) =
      delete;
  ~TestGameDashboardDelegate() override;

  void set_ukm_source_id(ukm::SourceId source_id) {
    ukm_source_id_ = source_id;
  }

  const std::vector<ukm::SourceId>& removed_ukm_source_ids() const {
    return removed_ukm_source_ids_;
  }

  // GameDashboardDelegate:
  void GetIsGame(const std::string& app_id, IsGameCallback callback) override;
  std::string GetArcAppName(const std::string& app_id) const override;
  void RecordGameWindowOpenedEvent(aura::Window* window) override;
  void ShowResizeToggleMenu(aura::Window* window) override;
  ukm::SourceId GetUkmSourceId(const std::string& app_id) override;
  void RemoveUkmSourceId(ukm::SourceId source_id) override;

 private:
  ukm::SourceId ukm_source_id_ = 123;
  std::vector<ukm::SourceId> removed_ukm_source_ids_;
};

}  // namespace ash

#endif  // ASH_GAME_DASHBOARD_TEST_GAME_DASHBOARD_DELEGATE_H_
