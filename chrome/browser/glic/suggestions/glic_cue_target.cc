// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/suggestions/glic_cue_target.h"

#include <algorithm>
#include <array>
#include <optional>
#include <tuple>
#include <utility>

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/notimplemented.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/account_settings/account_setting_service_factory.h"
#include "chrome/browser/contextual_cueing/contextual_cueing_controller.h"
#include "chrome/browser/contextual_cueing/contextual_cueing_metrics.h"
#include "chrome/browser/contextual_cueing/cueing_log.h"
#include "chrome/browser/contextual_cueing/features.h"
#include "chrome/browser/glic/actor/glic_actor_policy_checker.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_pref_names_internal.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_passkeys.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/resources/grit/glic_browser_resources.h"
#include "chrome/browser/glic/suggestions/glic_cue_tab_state.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/page_content_annotations/page_content_annotations_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/common/chrome_features.h"
#include "components/account_settings/account_setting_service.h"
#include "components/account_settings/account_settings.h"
#include "components/contextual_cueing/contextual_cueing_utils.h"
#include "components/optimization_guide/proto/features/contextual_cueing.pb.h"
#include "components/pdf/common/constants.h"
#include "components/prefs/pref_service.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/tabs/public/tab_handle_factory.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/models/image_model.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/gfx/image/image_skia.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/glic/browser_ui/glic_vector_icon_manager.h"
#endif

namespace glic {
namespace {

enum class HomepagePolicy {
  kDisallow,
  kAllowIfAutobrowseEnabled,
};

struct GlicVerticalSpec {
  const raw_ref<const base::Feature> feature;
  page_content_annotations::CategoryType category_type;
  const raw_ref<const base::FeatureParam<double>> threshold;
  contextual_cueing::UcbTargetKey ucb_key;
  HomepagePolicy homepage_policy;
};

// Ordered with default-enabled verticals first so IsAnyVerticalEnabled()
// short-circuits before default-disabled vertical flags (avoiding premature
// field trial activation), and defines deterministic tie-breaking when
// multiple verticals match with identical classifier scores.
auto GetGlicVerticalSpecs() {
  return std::to_array<GlicVerticalSpec>({
      {raw_ref(features::kGlicContextualCuesHandleShopping),
       page_content_annotations::CategoryType::kShopping,
       raw_ref(contextual_cueing::kShoppingClassifierThreshold),
       contextual_cueing::UcbTargetKey::kGlicShopping,
       HomepagePolicy::kDisallow},
      {raw_ref(features::kGlicContextualCuesHandleEdu),
       page_content_annotations::CategoryType::kEducation,
       raw_ref(contextual_cueing::kEduClassifierThreshold),
       contextual_cueing::UcbTargetKey::kGlicEdu, HomepagePolicy::kDisallow},
      {raw_ref(features::kGlicContextualCuesHandleTravel),
       page_content_annotations::CategoryType::kTravel,
       raw_ref(contextual_cueing::kTravelClassifierThreshold),
       contextual_cueing::UcbTargetKey::kGlicTravel,
       HomepagePolicy::kAllowIfAutobrowseEnabled},
  });
}

base::TimeDelta GetTimeSinceLastInvocation(Profile* profile) {
  if (!profile || !profile->GetPrefs()) {
    return base::TimeDelta::Max();
  }
  base::Time last_invoke_time =
      profile->GetPrefs()->GetTime(prefs::kGlicLastInvokedTime);
  if (last_invoke_time.is_null()) {
    return base::TimeDelta::Max();
  }
  return std::max(base::TimeDelta(), base::Time::Now() - last_invoke_time);
}

// Returns nullptr if `profile` is eligible, or a failure reason for logging.
const char* GetProfileIneligibilityReason(
    Profile* profile,
    const syncer::SyncService* sync_service,
    GlicEnabling& enabling) {
  if (!profile || !profile->GetPrefs()) {
    return "No profile or prefs.";
  }
  if (!sync_service || !sync_service->GetUserSettings()->GetSelectedTypes().Has(
                           syncer::UserSelectableType::kHistory)) {
    return "No sync service or no history sync.";
  }
  if (!enabling.IsAllowed()) {
    return "Glic is not allowed for profile.";
  }
  if (!GetGlicProviderSpec(profile).SupportsFeature(
          GlicFeature::kContextualCueing)) {
    return "Glic provider does not support contextual cueing.";
  }
  if (!profile->GetPrefs()->GetBoolean(prefs::kGlicPinnedToTabstrip)) {
    return "Glic is not pinned to tabstrip.";
  }
  if (base::FeatureList::IsEnabled(
          features::kGlicContextualCueV2ActiveUserBackoff) &&
      GetTimeSinceLastInvocation(profile) <
          base::Days(features::kMinDaysSinceLastInvocation.Get())) {
    return "Time since last invocation is too short.";
  }
  return nullptr;
}

}  // namespace

// static
void GlicCueTarget::Register(tabs::TabInterface& tab) {
#if BUILDFLAG(IS_ANDROID)
  NOTIMPLEMENTED() << "Glic contextual cue not yet implemented for Android.";
#else
  auto* glic_keyed_service = GlicKeyedService::Get(tab.GetProfile());
  if (!glic_keyed_service) {
    return;
  }

  auto* contextual_cueing_controller =
      contextual_cueing::ContextualCueingController::From(&tab);
  CHECK(contextual_cueing_controller);
  contextual_cueing_controller->RegisterCueTarget(
      contextual_cueing::CueTargetType::kGlic,
      std::make_unique<GlicCueTarget>(
          *glic_keyed_service,
          OptimizationGuideKeyedServiceFactory::GetForProfile(tab.GetProfile()),
          tab));
#endif
}

// static
bool GlicCueTarget::IsAnyVerticalEnabled() {
  return std::ranges::any_of(
      GetGlicVerticalSpecs(), [](const GlicVerticalSpec& spec) {
        return base::FeatureList::IsEnabled(*spec.feature);
      });
}

// static
bool GlicCueTarget::IsProfileEligible(Profile* profile,
                                      const syncer::SyncService* sync_service,
                                      GlicEnabling& enabling) {
  return GetProfileIneligibilityReason(profile, sync_service, enabling) ==
         nullptr;
}

GlicCueTarget::GlicCueTarget(
    GlicKeyedService& glic_keyed_service,
    OptimizationGuideKeyedService* optimization_guide_keyed_service,
    tabs::TabInterface& tab)
    : glic_keyed_service_(glic_keyed_service),
      optimization_guide_keyed_service_(optimization_guide_keyed_service),
      tab_(tab) {}

GlicCueTarget::~GlicCueTarget() = default;

contextual_cueing::CueTargetType GlicCueTarget::GetType() const {
  return contextual_cueing::CueTargetType::kGlic;
}

bool GlicCueTarget::RequiresModelExecution() const {
  return true;
}

void GlicCueTarget::CheckEligibility(
    base::WeakPtr<content::WebContents> web_contents,
    contextual_cueing::CueIntrusiveness intrusiveness,
    EligibilityCallback callback) {
  if (!web_contents) {
    CUEING_LOG("GlicCueTarget::CheckEligibility failed: WebContents gone.");
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback),
                                  EligibilityCheckResult{.eligible = false}));
    return;
  }

  GlicCueTabState* cue_tab_state = GlicCueTabState::From(&tab_.get());
  if (!cue_tab_state) {
    CUEING_LOG("GlicCueTarget::CheckEligibility failed: No GlicCueTabState");
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback),
                                  EligibilityCheckResult{.eligible = false}));
    return;
  }
  cue_tab_state->CheckEligibility(intrusiveness, std::move(callback), this);
}

std::vector<contextual_cueing::UcbTargetKey>
GlicCueTarget::GetMatchedUcbTargetKeys(
    const page_content_annotations::PageContentAnnotationsResult& result,
    content::WebContents* active_web_contents) const {
  if (!active_web_contents) {
    CUEING_LOG(
        "GlicCueTarget::GetMatchedUcbTargetKeys failed: No active "
        "WebContents.");
    return {};
  }

  if (result.GetType() !=
      page_content_annotations::AnnotationType::kCategoryClassifier) {
    CUEING_LOG(
        "GlicCueTarget::GetMatchedUcbTargetKeys failed: invalid "
        "PageContentAnnotationsResult");
    return {};
  }

  const auto specs = GetGlicVerticalSpecs();
  const bool is_homepage = contextual_cueing::IsHomepageUrl(
      active_web_contents->GetLastCommittedURL());
  std::optional<bool> is_autobrowse_enabled;
  auto can_show_on_homepage = [&](HomepagePolicy policy) {
    switch (policy) {
      case HomepagePolicy::kDisallow:
        return false;
      case HomepagePolicy::kAllowIfAutobrowseEnabled:
        if (!is_autobrowse_enabled.has_value()) {
          is_autobrowse_enabled =
              base::FeatureList::IsEnabled(features::kGlicActor) &&
              glic_keyed_service_->HasActorPolicyChecker() &&
              glic_keyed_service_->actor_policy_checker().CanActOnWeb();
        }
        return *is_autobrowse_enabled;
    }
  };
  std::array<std::optional<float>, std::tuple_size_v<decltype(specs)>>
      matched_scores;
  bool raw_passes_shopping = false;

  for (const page_content_annotations::Category& category :
       result.GetCategoryResults()) {
    for (size_t i = 0; i < specs.size(); ++i) {
      if (category.category_type != specs[i].category_type ||
          !(category.score > specs[i].threshold->Get())) {
        continue;
      }
      if (category.category_type ==
          page_content_annotations::CategoryType::kShopping) {
        raw_passes_shopping = true;
      }
      if (is_homepage && !can_show_on_homepage(specs[i].homepage_policy)) {
        continue;
      }
      matched_scores[i] = matched_scores[i]
                              ? std::max(*matched_scores[i], category.score)
                              : category.score;
    }
  }

  if (contextual_cueing::kDiscardShoppingPdfs.Get() &&
      active_web_contents->GetContentsMimeType() == pdf::kPDFMimeType &&
      raw_passes_shopping) {
    CUEING_LOG("GlicCueTarget::GetMatchedUcbTargetKeys discard shopping pdf");
    return {};
  }

  struct ScoredVertical {
    contextual_cueing::UcbTargetKey key;
    float score;
  };
  std::vector<ScoredVertical> matched_verticals;
  for (size_t i = 0; i < specs.size(); ++i) {
    if (matched_scores[i].has_value() &&
        base::FeatureList::IsEnabled(*specs[i].feature)) {
      matched_verticals.push_back({specs[i].ucb_key, *matched_scores[i]});
    }
  }

  // Order by descending classifier score while preserving table order on ties.
  std::ranges::stable_sort(
      matched_verticals, [](const ScoredVertical& a, const ScoredVertical& b) {
        return a.score > b.score;
      });

  std::vector<contextual_cueing::UcbTargetKey> keys;
  keys.reserve(matched_verticals.size());
  for (const ScoredVertical& vertical : matched_verticals) {
    keys.push_back(vertical.key);
  }
  CUEING_LOG(base::StringPrintf(
      "GlicCueTarget::GetMatchedUcbTargetKeys matched_count=%zu "
      "raw_passes_shopping=%d",
      keys.size(), raw_passes_shopping));
  return keys;
}

bool GlicCueTarget::ShouldIncludeActiveTabScriptTools() const {
  content::WebContents* web_contents = tab_->GetContents();
  if (!web_contents) {
    CUEING_LOG(
        "GlicCueTarget::ShouldIncludeActiveTabScriptTools: false (no "
        "WebContents).");
    return false;
  }
  if (!base::FeatureList::IsEnabled(features::kGlicContextualCuesWebMcp)) {
    CUEING_LOG(
        "GlicCueTarget::ShouldIncludeActiveTabScriptTools: false "
        "(kGlicContextualCuesWebMcp disabled).");
    return false;
  }
  if (!base::FeatureList::IsEnabled(::features::kGlicActor)) {
    CUEING_LOG(
        "GlicCueTarget::ShouldIncludeActiveTabScriptTools: false (kGlicActor "
        "disabled).");
    return false;
  }
  if (!glic_keyed_service_->HasActorPolicyChecker()) {
    CUEING_LOG(
        "GlicCueTarget::ShouldIncludeActiveTabScriptTools: false (no actor "
        "policy checker).");
    return false;
  }
  if (!glic_keyed_service_->actor_policy_checker().GlicApiCanActOnWeb()) {
    CUEING_LOG(
        "GlicCueTarget::ShouldIncludeActiveTabScriptTools: false "
        "(GlicApiCanActOnWeb is false).");
    return false;
  }
  if (glic_keyed_service_->actor_policy_checker().Evaluate(
          web_contents->GetLastCommittedURL()) ==
      GlicActorPolicyChecker::UrlBlockReason::kExplicitlyBlocked) {
    CUEING_LOG(
        "GlicCueTarget::ShouldIncludeActiveTabScriptTools: false (URL "
        "explicitly blocked by actor policy).");
    return false;
  }
  return true;
}

bool GlicCueTarget::SupportsPersonalContext() const {
  Profile* profile = tab_->GetProfile();
  if (!profile) {
    CUEING_LOG("GlicCueTarget::SupportsPersonalContext: false (no profile).");
    return false;
  }
  if (!GetGlicProviderSpec(profile).SupportsFeature(
          GlicFeature::kPersonalContext)) {
    CUEING_LOG(
        "GlicCueTarget::SupportsPersonalContext: false (provider does not "
        "support personal context).");
    return false;
  }
  account_settings::AccountSettingService* account_setting_service =
      AccountSettingServiceFactory::GetForProfile(profile);
  if (!account_setting_service) {
    CUEING_LOG(
        "GlicCueTarget::SupportsPersonalContext: false (no "
        "AccountSettingService).");
    return false;
  }
  static constexpr std::array<const account_settings::AccountSetting*, 4>
      kPersonalContextSettings = {
          &account_settings::kAccountSettingContextWorkspace,
          &account_settings::kAccountSettingContextPhotos,
          &account_settings::kAccountSettingContextSearch,
          &account_settings::kAccountSettingContextYoutube,
      };
  const bool has_enabled_setting = std::ranges::any_of(
      kPersonalContextSettings,
      [account_setting_service](
          const account_settings::AccountSetting* setting) {
        return account_setting_service->GetBoolean(*setting).value_or(false);
      });
  if (!has_enabled_setting) {
    CUEING_LOG(
        "GlicCueTarget::SupportsPersonalContext: false (no personal context "
        "account settings enabled).");
  }
  return has_enabled_setting;
}

bool GlicCueTarget::IsEligible() const {
  if (!IsAnyVerticalEnabled()) {
    CUEING_LOG(
        "GlicCueTarget::IsEligible failed: No Glic cue vertical enabled.");
    return false;
  }
  auto* window = tab_->GetBrowserWindowInterface();
  if (!window) {
    CUEING_LOG("GlicCueTarget::IsEligible failed: No window.");
    return false;
  }
  Profile* profile = tab_->GetProfile();
  syncer::SyncService* sync_service =
      profile ? SyncServiceFactory::GetForProfile(profile) : nullptr;
  if (const char* reason = GetProfileIneligibilityReason(
          profile, sync_service, glic_keyed_service_->enabling())) {
    CUEING_LOG(base::StrCat({"GlicCueTarget::IsEligible failed: ", reason}));
    return false;
  }
  return !glic_keyed_service_->IsPanelShowingForBrowser(*window);
}

void GlicCueTarget::OnAnchoredMessageClicked(
    contextual_cueing::CueActionData data) {
  InvokeGlic(std::move(data), /*should_autosubmit=*/true);
}

bool GlicCueTarget::SupportsEditPrompt() const {
  return true;
}

void GlicCueTarget::OnEditPrompt(contextual_cueing::CueActionData data) {
  InvokeGlic(std::move(data), /*should_autosubmit=*/false);
}

void GlicCueTarget::InvokeGlic(contextual_cueing::CueActionData data,
                               bool should_autosubmit) {
#if BUILDFLAG(IS_ANDROID)
  NOTIMPLEMENTED() << "Glic contextual cue not yet implemented for Android.";
#else
  if (!std::holds_alternative<contextual_cueing::GlicCueActionData>(data)) {
    return;
  }
  auto& glic_data = std::get<contextual_cueing::GlicCueActionData>(data);
  Target target(*tab_, NewConversation());
  GlicInvokeOptions options(
      std::move(target),
      glic::mojom::InvocationSource::kAutoOpenedByContextualCue);
  options.prompts.emplace_back(std::move(glic_data.prompt));

  CUEING_LOG(
      base::StringPrintf("Sharing %d tabs", glic_data.tabs_to_share.size()));
  options.tab_sharing = TabSharingOptions(std::move(glic_data.tabs_to_share),
                                          GlicPinTrigger::kContextualCue);

  if (should_autosubmit) {
    if (!GlicEnabling::HasConsentedForProfile(glic_keyed_service_->profile())) {
      options.fre_override = mojom::FreOverride::kTrustFirstInline;
    }
    glic_keyed_service_->InvokeWithAutoSubmit(
        InvokeWithAutoSubmitPasskeyProvider::GetPassKey(), std::move(options));
  } else {
    // If autosubmit is disabled, invoke with a prefilled prompt but don't
    // submit.
    glic_keyed_service_->Invoke(std::move(options));
  }
#endif
}

ui::ImageModel GlicCueTarget::GetAnchoredMessageIcon() const {
  gfx::ImageSkia* icon =
      ui::ResourceBundle::GetSharedInstance().GetImageSkiaNamed(
          IDR_GLIC_BUTTON_ALT_ICON);
  return icon ? ui::ImageModel::FromImageSkia(*icon) : ui::ImageModel();
}

ui::ImageModel GlicCueTarget::GetOmniboxChipIcon() const {
#if BUILDFLAG(IS_ANDROID)
  NOTIMPLEMENTED() << "Glic contextual cue not yet implemented for Android.";
  return ui::ImageModel();
#else
  return ui::ImageModel::FromVectorIcon(
      glic::GlicVectorIconManager::GetVectorIcon(IDR_GLIC_BUTTON_VECTOR_ICON),
      ui::kColorSysOnSurface, 16);
#endif
}

contextual_cueing::CueActionData GlicCueTarget::CueActionDataFromResponse(
    const optimization_guide::proto::ContextualCue& cue,
    std::vector<tabs::TabHandle> tabs_to_show) const {
  contextual_cueing::GlicCueActionData data;
  if (!cue.has_gemini_in_chrome_surface()) {
    CUEING_LOG("Missing Gemini surface data.");
    return data;
  }
  if (cue.gemini_in_chrome_surface().prompt().empty()) {
    CUEING_LOG("Missing prompt in Gemini surface data.");
    return data;
  }
  data.prompt = cue.gemini_in_chrome_surface().prompt();
  data.tabs_to_share = std::move(tabs_to_show);
  return data;
}

optimization_guide::proto::ContextualCueingSurface GlicCueTarget::GetSurface()
    const {
  return optimization_guide::proto::CONTEXTUAL_CUEING_SURFACE_GEMINI_IN_CHROME;
}

}  // namespace glic
