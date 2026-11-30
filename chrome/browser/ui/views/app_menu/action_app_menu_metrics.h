// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_APP_MENU_ACTION_APP_MENU_METRICS_H_
#define CHROME_BROWSER_UI_VIEWS_APP_MENU_ACTION_APP_MENU_METRICS_H_

#include <optional>
#include <string_view>

#include "base/timer/elapsed_timer.h"
#include "ui/actions/action_id.h"

namespace actions {
class BaseAction;
}  // namespace actions

// Records UMA histograms and user actions for ActionAppMenu.
class ActionAppMenuMetrics {
 public:
  // Where a menu action invocation originated.
  enum class ActionSource {
    kMenu,
    kSearchResult,
  };

  ActionAppMenuMetrics();
  ActionAppMenuMetrics(const ActionAppMenuMetrics&) = delete;
  ActionAppMenuMetrics& operator=(const ActionAppMenuMetrics&) = delete;
  ~ActionAppMenuMetrics();

  // Resets timers and session state, and records metrics for opening the menu.
  void OnMenuOpened();

  // Starts the search-input timer on the first search query input of a menu
  // session.
  void OnSearchInput();

  // Records metrics when a submenu is about to be shown.
  void OnWillShowSubMenu(actions::BaseAction* base_action);

  // Records metrics for a menu item represented by `base_action`, handling both
  // static ActionIds and dynamically generated submenu items (e.g. bookmarks,
  // recent tabs, profiles).
  void LogMenuAction(actions::BaseAction* base_action,
                     ActionSource source = ActionSource::kMenu);

  void LogSettingsSearch();

  // Records the percentage of device screen height occupied by the menu.
  void RecordMenuHeightPercentage(int menu_height, int screen_height);

  void SetTimerForTesting(base::ElapsedTimer timer);

 private:
  // Records metrics for a menu item with a known ActionId.
  void LogMenuActionWithId(actions::ActionId action_id);

  // Records `WrenchMenu.MenuAction` and, when logging a static search result,
  // `WrenchMenu.Search.SelectedAction`.
  void RecordMenuActionHistogram(int action_id);

  // Records `WrenchMenu.MenuAction` and, if this is the first action recorded
  // since the menu was opened, `WrenchMenu.TimeToAction` and
  // `WrenchMenu.TimeToAction.<time_to_action_suffix>`.
  void RecordAction(int action_id, std::string_view time_to_action_suffix);

  // Records `WrenchMenu.TimeToAction` if no action has been recorded since the
  // menu was opened.
  void RecordTimeToAction();

  // Records `WrenchMenu.Search.TimeToAction` and
  // `WrenchMenu.Search.TimeFromFirstKeystrokeToAction` once per menu open.
  void RecordSearchTimeToAction();

  // Time the menu has been open. Used to record WrenchMenu.TimeToAction*
  // histograms when an item is selected.
  base::ElapsedTimer menu_opened_timer_;

  // Started on the first search query input of the current menu session.
  std::optional<base::ElapsedTimer> first_search_input_timer_;

  // Whether a UMA menu action has been recorded since the menu was opened.
  // Prevents recording TimeToAction or repeated zoom actions multiple times
  // when in-place menu controls (like Zoom +/-) keep the menu open.
  bool uma_action_recorded_ = false;

  // Prevents recording search time-to-action metrics more than once per menu
  // session when repeatable actions (like Zoom +/-) keep the menu open.
  bool logged_search_time_to_action_ = false;

  // True only while logging a static ActionId clicked from search results, so
  // dynamic submenu items do not emit WrenchMenu.Search.SelectedAction.
  bool record_search_selected_action_ = false;
};

#endif  // CHROME_BROWSER_UI_VIEWS_APP_MENU_ACTION_APP_MENU_METRICS_H_
