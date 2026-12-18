// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_LEVEL_UP_MODEL_LEVEL_UP_METRICS_H_
#define IOS_CHROME_BROWSER_LEVEL_UP_MODEL_LEVEL_UP_METRICS_H_

enum class LevelUpEntryPoint;
enum class PromoStyleSheetAction;
enum class TaskType;

// Entry points logged for the `IOS.LevelUpPromo.EntryPoint` histogram when the
// Level Up promo onboarding screen is displayed.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(LevelUpPromoEntryPoint)
enum class LevelUpPromoEntryPoint {
  // Promos Manager.
  kPromo = 0,
  // Three-dot overflow menu.
  kOverflowMenu = 1,
  // Magic Stack card.
  kMagicStack = 2,
  // Task completion snackbar.
  kSnackbar = 3,
  kMaxValue = kSnackbar,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml:LevelUpPromoEntryPoint)

// UMA histogram names.
inline constexpr char kLevelUpTaskStartedHistogram[] =
    "IOS.LevelUp.TaskStarted";
inline constexpr char kLevelUpTaskCompletedHistogram[] =
    "IOS.LevelUp.TaskCompleted";
inline constexpr char kLevelUpNotificationsStateChangedHistogram[] =
    "IOS.LevelUp.NotificationsStateChanged";
inline constexpr char kLevelUpNewTaskNotificationsStateChangedHistogram[] =
    "IOS.LevelUp.NewTaskNotificationsStateChanged";
inline constexpr char kLevelUpLevelChangedHistogram[] =
    "IOS.LevelUp.LevelChanged";
inline constexpr char kLevelUpCurrentLevelHistogram[] =
    "IOS.LevelUp.CurrentLevel";
inline constexpr char kLevelUpOptInStateChangedHistogram[] =
    "IOS.LevelUp.OptInStateChanged";
inline constexpr char kLevelUpPromoActionHistogram[] =
    "IOS.LevelUpPromo.Action";
inline constexpr char kLevelUpPromoActionMagicStackHistogram[] =
    "IOS.LevelUpPromo.Action.MagicStack";
inline constexpr char kLevelUpPromoActionOverflowMenuHistogram[] =
    "IOS.LevelUpPromo.Action.OverflowMenu";
inline constexpr char kLevelUpPromoActionPromoHistogram[] =
    "IOS.LevelUpPromo.Action.Promo";
inline constexpr char kLevelUpPromoActionSnackbarHistogram[] =
    "IOS.LevelUpPromo.Action.Snackbar";
inline constexpr char kLevelUpPromoEntryPointHistogram[] =
    "IOS.LevelUpPromo.EntryPoint";

// Records that the user started the given `task_type` from the Level Up UI.
void RecordLevelUpTaskStarted(TaskType task_type);

// Records that the user completed the given `task_type`.
void RecordLevelUpTaskCompleted(TaskType task_type);

// Records that the user changed the Level Up notifications (progress updates)
// state to `enabled`.
void RecordLevelUpNotificationsStateChanged(bool enabled);

// Records that the user changed the Level Up new task notifications state to
// `enabled`.
void RecordLevelUpNewTaskNotificationsStateChanged(bool enabled);

// Records that the user's Level Up level changed to `level`.
void RecordLevelUpLevelChanged(int level);

// Records the opted-in user's current Level Up `level` when the scene becomes
// active.
void RecordLevelUpCurrentLevel(int level);

// Records that the user opted in (`opted_in` = true) or opted out (`opted_in` =
// false) of Level Up.
void RecordLevelUpOptInStateChanged(bool opted_in);

// Records the `entry_point` that opened the Level Up promo screen.
void RecordLevelUpPromoEntryPoint(LevelUpEntryPoint entry_point);

// Records `action` to both the aggregate `IOS.LevelUpPromo.Action` histogram
// and the corresponding entry-point variant.
void RecordLevelUpPromoAction(LevelUpEntryPoint entry_point,
                              PromoStyleSheetAction action);

#endif  // IOS_CHROME_BROWSER_LEVEL_UP_MODEL_LEVEL_UP_METRICS_H_
