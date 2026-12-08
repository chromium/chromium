// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/extensions/extension_settings_overridden_dialog.h"

#include <set>
#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/supports_user_data.h"
#include "base/time/time.h"
#include "base/types/to_address.h"
#include "chrome/browser/image_fetcher/image_fetcher_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_key.h"  // IWYU pragma: keep
#include "chrome/browser/ui/extensions/extensions_overrides/simple_overrides.h"
#include "chrome/browser/ui/extensions/search_override_stack.h"
#include "chrome/browser/ui/hats/hats_service.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/survey_config.h"
#include "chrome/common/channel_info.h"
#include "chrome/common/chrome_features.h"
#include "components/image_fetcher/core/image_fetcher_service.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_service.h"
#include "components/version_info/channel.h"
#include "components/version_info/version_info.h"
#include "extensions/browser/disable_reason.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_system.h"
#include "extensions/browser/install_prefs_helper.h"
#include "extensions/browser/management_policy.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "services/metrics/public/cpp/metrics_utils.h"
#include "services/metrics/public/cpp/ukm_builders.h"

namespace {

using extensions::ExtensionId;

constexpr char kShownExtensionDataKey[] = "shown_for_extensions";

// Ensures at most one explicit-choice dialog is open at a time across all
// browser windows (including across regular and off-the-record windows).
// If a user has a confirmation dialog open, this ensures they can
// search in all other windows without encountering a second instance of the
// same dialog.  Users should be able to search for information about the dialog
// itself, for examplle.
bool g_explicit_choice_dialog_showing = false;

// A series of helpers to record which profiles the dialog has already shown
// for (in this session only).
struct ShownExtensionSet : public base::SupportsUserData::Data {
  std::set<ExtensionId> shown_ids;
};

ShownExtensionSet* GetShownExtensionSet(Profile& profile,
                                        bool create_if_missing) {
  auto* shown_set = static_cast<ShownExtensionSet*>(
      profile.GetUserData(kShownExtensionDataKey));
  if (!shown_set && create_if_missing) {
    auto new_shown_set = std::make_unique<ShownExtensionSet>();
    shown_set = new_shown_set.get();
    profile.SetUserData(kShownExtensionDataKey, std::move(new_shown_set));
  }
  return shown_set;
}

bool HasShownFor(Profile& profile, const ExtensionId& id) {
  const ShownExtensionSet* shown_set = GetShownExtensionSet(profile, false);
  return shown_set && shown_set->shown_ids.count(id) > 0;
}

void MarkShownFor(Profile& profile, const ExtensionId& id) {
  ShownExtensionSet* shown_set = GetShownExtensionSet(profile, true);
  CHECK(shown_set, base::NotFatalUntil::M162);
  bool inserted = shown_set->shown_ids.insert(id).second;
  CHECK(inserted, base::NotFatalUntil::M162);
}

bool ShouldShowForSimpleOverrideExtension(
    Profile& profile,
    const extensions::Extension& extension) {
  if (!base::FeatureList::IsEnabled(
          extensions_features::kSearchEngineUnconditionalDialog)) {
    return false;
  }

  // Always read from the original profile so regular and off-the-record
  // sessions evaluate grandfathering against the same persisted timestamps.
  Profile* original_profile = profile.GetOriginalProfile();
  const base::Time enforcement_time = original_profile->GetPrefs()->GetTime(
      ExtensionSettingsOverriddenDialog::
          kSimpleOverrideBeginConfirmationTimestamp);
  if (enforcement_time.is_null()) {
    return false;
  }

  const base::Time install_time = extensions::GetFirstInstallTime(
      extensions::ExtensionPrefs::Get(original_profile), extension.id());

  // Prompt only for extensions installed at or after enforcement began.
  return !install_time.is_null() && install_time >= enforcement_time;
}

}  // namespace

ExtensionSettingsOverriddenDialog::Params::Params(
    extensions::ExtensionId controlling_extension_id,
    std::string extension_name,
    const char* extension_acknowledged_preference_name,
    const char* dialog_result_histogram_name,
    ShowParams show_params)
    : controlling_extension_id(std::move(controlling_extension_id)),
      extension_name(std::move(extension_name)),
      extension_acknowledged_preference_name(
          extension_acknowledged_preference_name),
      dialog_result_histogram_name(dialog_result_histogram_name),
      content(std::move(show_params)) {}

ExtensionSettingsOverriddenDialog::Params::~Params() = default;
ExtensionSettingsOverriddenDialog::Params::Params(Params&& params) = default;

ExtensionSettingsOverriddenDialog::ExtensionSettingsOverriddenDialog(
    Params params,
    Profile& profile)
    : params_(std::move(params)), profile_(profile) {
  CHECK(!params_.controlling_extension_id.empty(), base::NotFatalUntil::M162);
}

ExtensionSettingsOverriddenDialog::~ExtensionSettingsOverriddenDialog() =
    default;

// static
void ExtensionSettingsOverriddenDialog::RegisterProfilePrefs(
    user_prefs::PrefRegistrySyncable* registry) {
  registry->RegisterTimePref(kSimpleOverrideBeginConfirmationTimestamp,
                             base::Time());
}

// static
void ExtensionSettingsOverriddenDialog::
    InitializeSimpleOverrideConfirmationTimestamp(Profile& profile) {
  CHECK(!profile.IsOffTheRecord());
  PrefService* prefs = profile.GetPrefs();
  if (!base::FeatureList::IsEnabled(
          extensions_features::kSearchEngineUnconditionalDialog)) {
    // Clear the timestamp while disabled so a future re-enable starts a fresh
    // enforcement window and grandfathers extensions installed in the interim.
    prefs->ClearPref(kSimpleOverrideBeginConfirmationTimestamp);
    return;
  }

  if (prefs->GetTime(kSimpleOverrideBeginConfirmationTimestamp).is_null()) {
    prefs->SetTime(kSimpleOverrideBeginConfirmationTimestamp,
                   base::Time::Now());
  }
}

// static
bool ExtensionSettingsOverriddenDialog::HasAcknowledgedExtension(
    Profile& profile,
    const ExtensionId& id,
    const std::string& extension_acknowledged_preference_name) {
  bool pref_state = false;
  return extensions::ExtensionPrefs::Get(&profile)->ReadPrefAsBoolean(
             id, extension_acknowledged_preference_name, &pref_state) &&
         pref_state;
}

bool ExtensionSettingsOverriddenDialog::ShouldShow() {
  if (params_.controlling_extension_id.empty()) {
    return false;
  }

  if (UsesExplicitChoiceUi() && g_explicit_choice_dialog_showing) {
    return false;
  }

  if (HasShownFor(*profile_, params_.controlling_extension_id)) {
    return false;
  }

  if (HasAcknowledgedExtension(
          *profile_, params_.controlling_extension_id,
          params_.extension_acknowledged_preference_name)) {
    return false;
  }

  const extensions::Extension* extension =
      extensions::ExtensionRegistry::Get(base::to_address(profile_))
          ->enabled_extensions()
          .GetByID(params_.controlling_extension_id);
  CHECK(extension, base::NotFatalUntil::M162);

  // Don't display the dialog for force-installed extensions that can't be
  // disabled.
  if (extensions::ExtensionSystem::Get(base::to_address(profile_))
          ->management_policy()
          ->MustRemainEnabled(extension, nullptr)) {
    return false;
  }

  // Historically, "Simple Overrides" were exempt from this dialog. We are
  // removing that exemption, but we grandfather in extensions installed
  // before the policy change was enabled to prevent spamming existing users.
  // See bug: https://crbug.com/463711704.
  if (simple_overrides::IsSimpleOverrideExtension(*extension)) {
    return ShouldShowForSimpleOverrideExtension(*profile_, *extension);
  }

  return true;
}

SettingsOverriddenDialogController::ShowParams
ExtensionSettingsOverriddenDialog::GetShowParams() {
  CHECK(ShouldShow(), base::NotFatalUntil::M162);

  const extensions::Extension* extension =
      extensions::ExtensionRegistry::Get(base::to_address(profile_))
          ->enabled_extensions()
          .GetByID(params_.controlling_extension_id);

  CHECK(extension, base::NotFatalUntil::M162);

  return params_.content;
}

image_fetcher::ImageFetcher*
ExtensionSettingsOverriddenDialog::GetImageFetcher() {
  image_fetcher::ImageFetcherService* service =
      ImageFetcherServiceFactory::GetForKey(profile_->GetProfileKey());
  return service ? service->GetImageFetcher(
                       image_fetcher::ImageFetcherConfig::kNetworkOnly)
                 : nullptr;
}

void ExtensionSettingsOverriddenDialog::OnDialogWillBeShown() {
  CHECK(ShouldShow(), base::NotFatalUntil::M162);
  show_time_ = base::TimeTicks::Now();

  if (UsesExplicitChoiceUi()) {
    CHECK(!g_explicit_choice_dialog_showing);
    active_dialog_reset_.emplace(&g_explicit_choice_dialog_showing, true);
  }

  MarkShownFor(*profile_, params_.controlling_extension_id);
  // Extension state lives on the original profile; so does the dedupe.
  if (params_.search_override_stack) {
    extensions::RecordSearchOverrideStackMetricsOnce(
        *profile_->GetOriginalProfile(), params_.controlling_extension_id,
        *params_.search_override_stack);
  }
}

void ExtensionSettingsOverriddenDialog::HandleDialogResult(
    DialogResult result) {
  CHECK(!params_.controlling_extension_id.empty(), base::NotFatalUntil::M162);
  CHECK(HasShownFor(*profile_, params_.controlling_extension_id),
        base::NotFatalUntil::M162);

  // Release the active-dialog lock before any early return or result callback
  // so rejecting one extension can immediately prompt for another overriding
  // extension.
  active_dialog_reset_.reset();

  // It's possible the extension was removed or disabled while the dialog was
  // being displayed. If this is the case, bail early.
  if (!extensions::ExtensionRegistry::Get(base::to_address(profile_))
           ->enabled_extensions()
           .Contains(params_.controlling_extension_id)) {
    return;
  }

  switch (result) {
    case DialogResult::kChangeSettingsBack:
      DisableControllingExtension();
      break;
    case DialogResult::kKeepNewSettings:
      AcknowledgeControllingExtension();
      break;
    case DialogResult::kDialogDismissed:
    case DialogResult::kDialogClosedWithoutUserAction:
      // Do nothing; the dialog will display on the next run of Chrome.
      break;
  }

  base::UmaHistogramEnumeration(params_.dialog_result_histogram_name, result);
  if (params_.search_override_stack) {
    extensions::RecordSearchOverrideStackDialogResult(
        *params_.search_override_stack, result);
  }

  if (dialog_result_callback_) {
    CHECK(base::FeatureList::IsEnabled(
        extensions_features::kSearchEngineExplicitChoiceDialog));
    std::move(dialog_result_callback_).Run(result);
  }

  if (params_.hats_survey_trigger) {
    base::TimeDelta duration = show_time_.is_null()
                                   ? base::TimeDelta()
                                   : base::TimeTicks::Now() - show_time_;
    MaybeShowHatsSurvey(
        base::to_address(profile_), *params_.hats_survey_trigger, result,
        duration, params_.extension_name, params_.controlling_extension_id);
  }
}

// static
void ExtensionSettingsOverriddenDialog::MaybeShowHatsSurvey(
    Profile* profile,
    const std::string& survey_trigger,
    DialogResult result,
    base::TimeDelta duration,
    const std::string& extension_name,
    const std::string& extension_id) {
  HatsService* hats_service =
      HatsServiceFactory::GetForProfile(profile, /*create_if_necessary=*/true);
  if (!hats_service) {
    return;
  }

  SurveyStringData data_map;
  data_map[kHatsPsdChannel] =
      std::string(version_info::GetChannelString(chrome::GetChannel()));

  std::string user_choice;
  switch (result) {
    case DialogResult::kChangeSettingsBack:
      user_choice = kHatsUserChoicePreviousProvider;
      break;
    case DialogResult::kKeepNewSettings:
      user_choice = kHatsUserChoiceNewProvider;
      break;
    case DialogResult::kDialogDismissed:
      user_choice = kHatsUserChoiceDismissed;
      break;
    case DialogResult::kDialogClosedWithoutUserAction:
      user_choice = kHatsUserChoiceClosedWithoutUserAction;
      break;
    default:
      NOTREACHED();
  }
  data_map[kHatsPsdUserChoice] = user_choice;

  data_map[kHatsPsdTimeDialogVisible] = base::NumberToString(
      ukm::GetExponentialBucketMinForUserTiming(duration.InSeconds()));
  data_map[kHatsPsdNewExtensionName] = extension_name;
  data_map[kHatsPsdNewExtensionId] = extension_id;

  hats_service->LaunchDelayedSurvey(survey_trigger, /*timeout_ms=*/5000, {},
                                    data_map);
}

void ExtensionSettingsOverriddenDialog::SetDialogResultCallback(
    DialogResultCallback callback) {
  CHECK(base::FeatureList::IsEnabled(
      extensions_features::kSearchEngineExplicitChoiceDialog));
  dialog_result_callback_ = std::move(callback);
}

bool ExtensionSettingsOverriddenDialog::UsesExplicitChoiceUi() const {
  return base::FeatureList::IsEnabled(
             extensions_features::kSearchEngineExplicitChoiceDialog) &&
         params_.content.new_setting && params_.content.previous_setting;
}

void ExtensionSettingsOverriddenDialog::DisableControllingExtension() {
  extensions::ExtensionRegistrar::Get(base::to_address(profile_))
      ->DisableExtension(params_.controlling_extension_id,
                         {extensions::disable_reason::DISABLE_USER_ACTION});
}

void ExtensionSettingsOverriddenDialog::AcknowledgeControllingExtension() {
  extensions::ExtensionPrefs::Get(base::to_address(profile_))
      ->UpdateExtensionPref(params_.controlling_extension_id,
                            params_.extension_acknowledged_preference_name,
                            base::Value(true));
}
