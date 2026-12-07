// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DEFAULT_BROWSER_DEFAULT_BROWSER_CONTROLLER_H_
#define CHROME_BROWSER_DEFAULT_BROWSER_DEFAULT_BROWSER_CONTROLLER_H_

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/default_browser/default_browser_setter.h"
#include "chrome/browser/shell_integration.h"

namespace default_browser {

class DefaultBrowserManager;

using DefaultBrowserControllerCompletionCallback =
    base::OnceCallback<void(DefaultBrowserState)>;

// UMA enum for tracking entrypoints to Default Browser settings flows.
// These values are persisted to logs. Entries should not be
// renumbered and numeric values should never be reused.
//
// LINT.IfChange(DefaultBrowserEntrypointType)
enum class DefaultBrowserEntrypointType {
  // Infobar shown during startup when Chrome is not the default browser.
  kStartupInfobar = 0,
  // Default browser Settings page UI.
  kSettingsPage = 1,
  // Default browser change detected os notification.
  kChangeDetectedNotification = 2,
  // Bubble dialog anchored to app menu button.
  kBubbleDialog = 3,
  // Modal dialog with settings illustration.
  kModalDialogWithSettingsIllustration = 4,
  // Modal dialog without settings illustration.
  kModalDialogWithoutSettingsIllustration = 5,
  // Sticky modal dialog with settings illustration.
  kStickyModalDialogWithSettingsIllustration = 6,
  // Sticky modal dialog without settings illustration.
  kStickyModalDialogWithoutSettingsIllustration = 7,
  // "Set as default" item in the app menu.
  kAppMenu = 8,
  // First-run default browser step.
  kFirstRunDefaultBrowser = 9,
  // First-run feature showcase default browser step.
  kFirstRunFeatureShowcase = 10,
  // First-run welcome screen.
  kFirstRunWelcome = 11,
  kMaxValue = kFirstRunWelcome,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ui/histograms.xml:DefaultBrowserEntrypointType)

// UMA enum for tracking interactions a user can have when presented with
// default browser setting methods.
// These values are persisted to logs. Entries should not be
// renumbered and numeric values should never be reused.
//
// LINT.IfChange(DefaultBrowserInteractionType)
enum class DefaultBrowserInteractionType {
  kAccepted = 0,
  kIgnored = 1,
  kDismissed = 2,
  kClosedOnDefaultRestored = 3,
  kMaxValue = kClosedOnDefaultRestored
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ui/enums.xml:DefaultBrowserUserInteraction)

// Retry counts at or above this value are reported in a single "3+" bucket of
// the `RetryCount` histogram.
inline constexpr int kMaxRecordedRetryCount = 3;

// DefaultBrowserController acts a bridge between UI and the setter, is
// responsible for starting the setter based on user input, and recording
// metrics. It must not outlive DefaultBrowserManager.
class DefaultBrowserController {
 public:
  DefaultBrowserController(DefaultBrowserManager& manager,
                           DefaultBrowserSetterType setter_type,
                           DefaultBrowserEntrypointType ui_entrypoint);
  ~DefaultBrowserController();

  DefaultBrowserController(const DefaultBrowserController&) = delete;
  DefaultBrowserController& operator=(const DefaultBrowserController&) = delete;

  DefaultBrowserSetterType setter_type() const { return setter_type_; }

  // Called by UI based on user interactions. `OnAccepted()` doesn't run
  // `on_setter_completion_callback` if a newer accept replaces its run.
  void OnShown();
  void OnAccepted(
      DefaultBrowserControllerCompletionCallback on_setter_completion_callback,
      const DefaultBrowserSetter::ExecuteParams& params = {});
  void OnIgnored();
  void OnDismissed();
  void OnClosedOnDefaultRestored();

  static void RecordRetryCount(DefaultBrowserEntrypointType ui_entrypoint,
                               int retry_count);

 private:
  void IncrementShownMetric();
  void RecordInteractionMetric(DefaultBrowserInteractionType interaction);

  const raw_ref<DefaultBrowserManager> manager_;

  const DefaultBrowserSetterType setter_type_;

  // Stores the UI entrypoint type that requested this controller.
  const DefaultBrowserEntrypointType ui_entrypoint_;
};

}  // namespace default_browser

#endif  // CHROME_BROWSER_DEFAULT_BROWSER_DEFAULT_BROWSER_CONTROLLER_H_
