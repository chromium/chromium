// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_EXTENSIONS_EXTENSION_SETTINGS_OVERRIDDEN_DIALOG_H_
#define CHROME_BROWSER_UI_EXTENSIONS_EXTENSION_SETTINGS_OVERRIDDEN_DIALOG_H_

#include <memory>
#include <optional>
#include <string>

#include "base/auto_reset.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr_exclusion.h"
#include "base/memory/raw_ref.h"
#include "base/time/time.h"
#include "chrome/browser/ui/extensions/search_override_stack.h"
#include "chrome/browser/ui/extensions/settings_overridden_dialog_controller.h"
#include "extensions/common/extension_id.h"

class Profile;

namespace gfx {
struct VectorIcon;
}  // namespace gfx

namespace image_fetcher {
class ImageFetcher;
}  // namespace image_fetcher

namespace user_prefs {
class PrefRegistrySyncable;
}  // namespace user_prefs

// The controller for a settings overridden dialog that manages settings
// overridden by an extension. The user has the option to acknowledge or
// disable the extension.
class ExtensionSettingsOverriddenDialog
    : public SettingsOverriddenDialogController {
 public:
  // Preference key to store the timestamp when the simple override enforcement
  // began. Used to grandfather in existing installations.
  static constexpr char kSimpleOverrideBeginConfirmationTimestamp[] =
      "extensions.simple_override_begin_confirmation_timestamp";

  struct Params {
    // Chromium style requires an explicit ctor - which means we need more than
    // one : (
    Params(extensions::ExtensionId controlling_extension_id,
           std::string extension_name,
           const char* extension_acknowledged_preference_name,
           const char* dialog_result_histogram_name,
           ShowParams show_params);
    Params(Params&& params);
    Params(const Params& params) = delete;
    ~Params();

    // The ID of the extension controlling the associated setting.
    extensions::ExtensionId controlling_extension_id;
    // The name of the extension controlling the associated setting.
    std::string extension_name;
    // The name of the preference to use to mark an extension as
    // acknowledged by the user.
    std::string extension_acknowledged_preference_name;
    // The name of the histogram to use when recording the result of the
    // dialog.
    std::string dialog_result_histogram_name;

    // The text and similar content required for the dialog.
    ShowParams content;

    // The HaTS survey trigger to use, if any. If specified, will attempt to
    // show a survey for the specified trigger.
    std::optional<std::string> hats_survey_trigger;

    // Set for search dialogs only. Recorded when the dialog is shown, and
    // again with the user's choice.
    std::optional<extensions::SearchOverrideStackInfo> search_override_stack;
  };

  ExtensionSettingsOverriddenDialog(Params params, Profile& profile);
  ExtensionSettingsOverriddenDialog(const ExtensionSettingsOverriddenDialog&) =
      delete;
  ExtensionSettingsOverriddenDialog& operator=(
      const ExtensionSettingsOverriddenDialog&) = delete;
  ~ExtensionSettingsOverriddenDialog() override;

  static void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry);

  // Records the enforcement start timestamp on profile startup when the
  // unconditional dialog feature is enabled, or clears it when disabled.
  static void InitializeSimpleOverrideConfirmationTimestamp(Profile& profile);

  // Returns true if the extension with the given `id` has already been
  // acknowledged.
  static bool HasAcknowledgedExtension(
      Profile& profile,
      const extensions::ExtensionId& id,
      const std::string& extension_acknowledged_preference_name);

  // SettingsOverriddenDialogController:
  bool ShouldShow() override;
  ShowParams GetShowParams() override;
  image_fetcher::ImageFetcher* GetImageFetcher() override;
  void OnDialogWillBeShown() override;
  void HandleDialogResult(DialogResult result) override;

  // Sets a callback to be invoked when the dialog result is handled.
  using DialogResultCallback = base::OnceCallback<void(DialogResult result)>;
  void SetDialogResultCallback(DialogResultCallback callback);

  // Potentially triggers a HaTS survey, for the trigger value supplied in
  // dialog parameters.
  static void MaybeShowHatsSurvey(Profile* profile,
                                  const std::string& survey_trigger,
                                  DialogResult result,
                                  base::TimeDelta duration,
                                  const std::string& extension_name,
                                  const std::string& extension_id);

  // Constants for HaTS survey PSD keys and values.
  static constexpr char kHatsPsdChannel[] = "Channel";
  static constexpr char kHatsPsdUserChoice[] = "User choice";
  static constexpr char kHatsPsdTimeDialogVisible[] =
      "Duration dialog was visible";
  static constexpr char kHatsPsdNewExtensionName[] = "New extension name";
  static constexpr char kHatsPsdNewExtensionId[] = "New extension ID";

  static constexpr char kHatsUserChoiceNewProvider[] = "New provider";
  static constexpr char kHatsUserChoicePreviousProvider[] = "Previous provider";
  static constexpr char kHatsUserChoiceDismissed[] = "Dismissed";
  static constexpr char kHatsUserChoiceClosedWithoutUserAction[] =
      "Closed without user action";

 private:
  // Returns true when the explicit-choice feature is enabled and the dialog
  // parameters contain the information required for an explicit choice dialog
  // (not all dialogs utilize the explicit choice UI).
  bool UsesExplicitChoiceUi() const;

  // Disables the extension that controls the setting.
  void DisableControllingExtension();

  // Acknowledges the extension controlling the setting, preventing future
  // prompting.
  void AcknowledgeControllingExtension();

  // Configuration, display content, and metrics metadata for the dialog.
  const Params params_;

  // The profile associated with the controller.
  const raw_ref<Profile> profile_;

  DialogResultCallback dialog_result_callback_;

  // Holds the process-wide active-dialog lock while an explicit-choice dialog
  // is open.
  std::optional<base::AutoReset<bool>> active_dialog_reset_;

  // Time the dialog was shown.
  base::TimeTicks show_time_;
};

#endif  // CHROME_BROWSER_UI_EXTENSIONS_EXTENSION_SETTINGS_OVERRIDDEN_DIALOG_H_
