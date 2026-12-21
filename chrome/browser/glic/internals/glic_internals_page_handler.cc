// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/internals/glic_internals_page_handler.h"

#include <algorithm>
#include <cstdio>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/command_line.h"
#include "base/containers/enum_set.h"
#include "base/containers/flat_set.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/tag_converters.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/glic/actor/glic_actor_policy_checker.h"
#include "chrome/browser/glic/common/glic_relaunch.h"
#include "chrome/browser/glic/common/local_hotkey_manager.h"
#include "chrome/browser/glic/experimental_opt_in/glic_experimental_opt_in_controller.h"
#include "chrome/browser/glic/experimental_triggering/glic_experimental_triggering_manager.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_hotkey.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/glic_features.mojom.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_fre_store.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_passkeys.h"
#include "chrome/browser/glic/public/glic_provider_change.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/service/glic_instance_coordinator_impl.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/startup_data.h"
#include "chrome/browser/subscription_eligibility/subscription_eligibility_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/glic/glic_pref_names.h"
#include "components/google/core/common/google_util.h"
#include "components/prefs/pref_service.h"
#include "components/skills/features.h"
#include "components/subscription_eligibility/subscription_eligibility_service.h"
#include "components/sync/service/sync_service.h"
#include "components/sync_device_info/device_info.h"
#include "components/tabs/public/tab_interface.h"
#include "components/variations/service/variations_service.h"
#include "components/variations/service/variations_service_utils.h"
#include "content/public/browser/web_contents.h"
#include "net/base/url_util.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "third_party/blink/public/common/features.h"
#include "ui/base/device_form_factor.h"
#include "ui/base/l10n/l10n_util.h"

namespace glic {

namespace {

mojom::GlicExperimentalTriggeringState ConvertGlicExperimentalTriggeringState(
    syncer::DeviceInfo::GlicExperimentalTriggeringState state) {
  switch (state) {
    case syncer::DeviceInfo::GlicExperimentalTriggeringState::kUnavailable:
      return mojom::GlicExperimentalTriggeringState::kUnavailable;
    case syncer::DeviceInfo::GlicExperimentalTriggeringState::kNeedsOptIn:
      return mojom::GlicExperimentalTriggeringState::kNeedsOptIn;
    case syncer::DeviceInfo::GlicExperimentalTriggeringState::kReady:
      return mojom::GlicExperimentalTriggeringState::kReady;
  }
}

// Returns the features that `spec` supports. For consumer Gemini, this checks
// each feature's flag, which activates its field trial.
std::vector<mojom::GlicFeature> GetSupportedFeatures(
    const GlicProviderSpec& spec) {
  std::vector<mojom::GlicFeature> features;
  for (GlicFeature feature : base::EnumSet<GlicFeature>::All()) {
    if (spec.SupportsFeature(feature)) {
      features.push_back(feature);
    }
  }
  return features;
}

mojom::ProfileEnablementPtr BuildProfileEnablement(
    content::BrowserContext* browser_context,
    const GlicActorPolicyChecker* actor_policy_checker) {
  Profile* profile = Profile::FromBrowserContext(browser_context);
  GlicEnabling::ProfileEnablement enablement =
      GlicEnabling::EnablementForProfile(profile);

  auto result = mojom::ProfileEnablement::New();
  result->feature_enabled = enablement.feature_enabled;
  result->is_regular_profile = enablement.is_regular_profile;
  result->gemini_account_eligibility_checked =
      GetGlicProviderSpec(profile).RequiresGeminiAccountEligibility();
  result->is_rolled_out = enablement.is_rolled_out;
  result->primary_account_is_capable = enablement.primary_account_is_capable;
  result->primary_account_is_fully_signed_in =
      enablement.primary_account_is_fully_signed_in;
  result->allowed_by_chrome_policy = enablement.allowed_by_chrome_policy;
  result->allowed_by_remote_admin = enablement.allowed_by_remote_admin;
  result->allowed_by_remote_other = enablement.allowed_by_remote_other;
  result->fre_is_consented = enablement.fre_is_consented;
  result->allowed_by_country_filter = enablement.allowed_by_country_filter;
  result->allowed_by_locale_filter = enablement.allowed_by_locale_filter;
  result->live_allowed = enablement.live_allowed;
  result->share_image_allowed = enablement.share_image_allowed;
  auto* service = GlicKeyedService::Get(profile);
  result->actuation_is_consented =
      (service && service->enabling().GetUserEnabledActuationOnWeb());

  if (service) {
    result->glic_experimental_triggering_state =
        ConvertGlicExperimentalTriggeringState(
            service->enabling().GetExperimentalTriggeringState());
  } else {
    result->glic_experimental_triggering_state =
        mojom::GlicExperimentalTriggeringState::kUnavailable;
  }

  using CannotActReason = ::glic::CannotActReason;
  if (actor_policy_checker) {
    if (actor_policy_checker->CanActOnWeb()) {
      result->actuation_eligibility = mojom::ActuationEligibility::kEligible;
    } else {
      switch (actor_policy_checker->CannotActOnWebReason()) {
        case CannotActReason::kAccountCapabilityIneligible:
          result->actuation_eligibility =
              mojom::ActuationEligibility::kMissingAccountCapability;
          break;
        case CannotActReason::kAccountMissingChromeBenefits:
          result->actuation_eligibility =
              mojom::ActuationEligibility::kMissingChromeBenefits;
          break;
        case CannotActReason::kDisabledByPolicy:
          result->actuation_eligibility =
              mojom::ActuationEligibility::kDisabledByPolicy;
          break;
        case CannotActReason::kEnterpriseWithoutManagement:
          result->actuation_eligibility =
              mojom::ActuationEligibility::kEnterpriseWithoutManagement;
          break;
        case CannotActReason::kProviderUnsupported:
          result->actuation_eligibility =
              mojom::ActuationEligibility::kProviderUnsupported;
          break;
        case CannotActReason::kNone:
          NOTREACHED();
      }
    }

    if (actor_policy_checker->GlicApiCanActOnWeb()) {
      result->glic_api_actuation_eligibility =
          mojom::ActuationEligibility::kEligible;
    } else {
      switch (actor_policy_checker->GlicApiCannotActOnWebReason()) {
        case CannotActReason::kAccountCapabilityIneligible:
          result->glic_api_actuation_eligibility =
              mojom::ActuationEligibility::kMissingAccountCapability;
          break;
        case CannotActReason::kAccountMissingChromeBenefits:
          result->glic_api_actuation_eligibility =
              mojom::ActuationEligibility::kMissingChromeBenefits;
          break;
        case CannotActReason::kDisabledByPolicy:
          result->glic_api_actuation_eligibility =
              mojom::ActuationEligibility::kDisabledByPolicy;
          break;
        case CannotActReason::kEnterpriseWithoutManagement:
          result->glic_api_actuation_eligibility =
              mojom::ActuationEligibility::kEnterpriseWithoutManagement;
          break;
        case CannotActReason::kProviderUnsupported:
          result->glic_api_actuation_eligibility =
              mojom::ActuationEligibility::kProviderUnsupported;
          break;
        case CannotActReason::kNone:
          NOTREACHED();
      }
    }
  } else if (!GetGlicProviderSpec(profile).IsActuationSupported()) {
    // Without a policy checker (e.g. Glic isn't enabled for the profile), the
    // provider can still rule out actuation.
    result->actuation_eligibility =
        mojom::ActuationEligibility::kProviderUnsupported;
    result->glic_api_actuation_eligibility =
        mojom::ActuationEligibility::kProviderUnsupported;
  } else {
    // If there is no GlicKeyedService (e.g., due to country filter),
    // default to missing capability or disabled by policy.
    result->actuation_eligibility =
        mojom::ActuationEligibility::kMissingAccountCapability;
    result->glic_api_actuation_eligibility =
        mojom::ActuationEligibility::kMissingAccountCapability;
  }

  return result;
}

std::string InvocationSourceToString(glic::mojom::InvocationSource source) {
  // LINT.IfChange(InvocationSource)
  switch (source) {
    case glic::mojom::InvocationSource::kOsButton:
      return "kOsButton";
    case glic::mojom::InvocationSource::kOsButtonMenu:
      return "kOsButtonMenu";
    case glic::mojom::InvocationSource::kOsHotkey:
      return "kOsHotkey";
    case glic::mojom::InvocationSource::kTopChromeButton:
      return "kTopChromeButton";
    case glic::mojom::InvocationSource::kFre:
      return "kFre";
    case glic::mojom::InvocationSource::kProfilePicker:
      return "kProfilePicker";
    case glic::mojom::InvocationSource::kNudge:
      return "kNudge";
    case glic::mojom::InvocationSource::kThreeDotsMenu:
      return "kThreeDotsMenu";
    case glic::mojom::InvocationSource::kUnsupported:
      return "kUnsupported";
    case glic::mojom::InvocationSource::kWhatsNew:
      return "kWhatsNew";
    case glic::mojom::InvocationSource::kAfterSignIn:
      return "kAfterSignIn";
    case glic::mojom::InvocationSource::kSharedTab:
      return "kSharedTab";
    case glic::mojom::InvocationSource::kActorTaskIcon:
      return "kActorTaskIcon";
    case glic::mojom::InvocationSource::kSharedImage:
      return "kSharedImage";
    case glic::mojom::InvocationSource::kHandoffButton:
      return "kHandoffButton";
    case glic::mojom::InvocationSource::kSkills:
      return "kSkills";
    case glic::mojom::InvocationSource::kAutoOpenedByContextualCue:
      return "kAutoOpenedByContextualCue";
    case glic::mojom::InvocationSource::kPdfSummarizeButton:
      return "kPdfSummarizeButton";
    case glic::mojom::InvocationSource::kNavigationCapture:
      return "kNavigationCapture";
    case glic::mojom::InvocationSource::kAutoOpenedForPdf:
      return "kAutoOpenedForPdf";
    case glic::mojom::InvocationSource::kCaptureRegionHotkey:
      return "kCaptureRegionHotkey";
    case glic::mojom::InvocationSource::kIph:
      return "kIph";
    case glic::mojom::InvocationSource::kAnchoredContextualCue:
      return "kAnchoredContextualCue";
    case glic::mojom::InvocationSource::kWebContentsContextMenu:
      return "kWebContentsContextMenu";
    case glic::mojom::InvocationSource::kTextSelectionNudge:
      return "kTextSelectionNudge";
    case glic::mojom::InvocationSource::kTextSelectionWidget:
      return "kTextSelectionWidget";
    case glic::mojom::InvocationSource::kZeroStateAutoSummarize:
      return "kZeroStateAutoSummarize";
    case glic::mojom::InvocationSource::kUniversalCart:
      return "kUniversalCart";
    case glic::mojom::InvocationSource::kExperimentalTriggering:
      return "kExperimentalTriggering";
    case glic::mojom::InvocationSource::kPasswordChange:
      return "kPasswordChange";
    case glic::mojom::InvocationSource::kAutofill:
      return "kAutofill";
    case glic::mojom::InvocationSource::kToolbarButton:
      return "kToolbarButton";
    case glic::mojom::InvocationSource::kIndigoPageAction:
      return "kIndigoPageAction";
    case glic::mojom::InvocationSource::kWebDragDrop:
      return "kWebDragDrop";
    case glic::mojom::InvocationSource::kPromotionPage:
      return "kPromotionPage";
    case glic::mojom::InvocationSource::kDaisyChainOnNewTab:
      return "kDaisyChainOnNewTab";
    case glic::mojom::InvocationSource::kDaisyChainOnFollowLink:
      return "kDaisyChainOnFollowLink";
    case glic::mojom::InvocationSource::kConversationSwitch:
      return "kConversationSwitch";
    case glic::mojom::InvocationSource::kDetachAttachButton:
      return "kDetachAttachButton";
    case glic::mojom::InvocationSource::kTabRestore:
      return "kTabRestore";
    case glic::mojom::InvocationSource::kReshowInactive:
      return "kReshowInactive";
    case glic::mojom::InvocationSource::kTabContextMenu:
      return "kTabContextMenu";
    case glic::mojom::InvocationSource::kWebContinuity:
      return "kWebContinuity";
    case glic::mojom::InvocationSource::kHistoryPageChatLinkout:
      return "kHistoryPageChatLinkout";
    case glic::mojom::InvocationSource::kContextHubTopics:
      return "kContextHubTopics";
    case glic::mojom::InvocationSource::kContextHubAutoTodos:
      return "kContextHubAutoTodos";
    case glic::mojom::InvocationSource::kWebContentsContextMenuLink:
      return "kWebContentsContextMenuLink";
    case glic::mojom::InvocationSource::kWebContentsContextMenuPage:
      return "kWebContentsContextMenuPage";
    case glic::mojom::InvocationSource::kWebContentsContextMenuTextSelection:
      return "kWebContentsContextMenuTextSelection";
    case glic::mojom::InvocationSource::kActorTool:
      return "kActorTool";
    case glic::mojom::InvocationSource::kActivityListBubble:
      return "kActivityListBubble";
    case glic::mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout:
      return "kHistoryPageCriticalActionChatLinkout";
    case glic::mojom::InvocationSource::kContextHubRecordReplay:
      return "kContextHubRecordReplay";
    case glic::mojom::InvocationSource::kActorTaskTabAdded:
      return "kActorTaskTabAdded";
  }
  LOG(ERROR) << "Unexpected value for InvocationSource: "
             << static_cast<int>(source);
  return "Unknown";
  // LINT.ThenChange(//chrome/common/glic_enums.mojom:InvocationSource)
}

std::string FeatureModeToString(glic::mojom::FeatureMode mode) {
  switch (mode) {
    case glic::mojom::FeatureMode::kUnspecified:
      return "kUnspecified";
    case glic::mojom::FeatureMode::kImageGeneration:
      return "kImageGeneration";
    case glic::mojom::FeatureMode::kActuation:
      return "kActuation";
    case glic::mojom::FeatureMode::kExperimentalTriggering:
      return "kExperimentalTriggering";
    case glic::mojom::FeatureMode::kUniversalCart:
      return "kUniversalCart";
    case glic::mojom::FeatureMode::kPromotionPage:
      return "kPromotionPage";
    case glic::mojom::FeatureMode::kPasswordChange:
      return "kPasswordChange";
    case glic::mojom::FeatureMode::kWebContinuity:
      return "kWebContinuity";
  }
  LOG(ERROR) << "Unexpected value for FeatureMode: " << static_cast<int>(mode);
  return "Unknown";
}

std::string FreOverrideToString(glic::mojom::FreOverride fre_override) {
  switch (fre_override) {
    case glic::mojom::FreOverride::kUnspecified:
      return "kUnspecified";
    case glic::mojom::FreOverride::kTrustFirstText:
      return "kTrustFirstText";
    case glic::mojom::FreOverride::kTrustFirstClick:
      return "kTrustFirstClick";
    case glic::mojom::FreOverride::kTrustFirstInline:
      return "kTrustFirstInline";
    case glic::mojom::FreOverride::kNativeFre:
      return "kNativeFre";
  }
  LOG(ERROR) << "Unexpected value for FreOverride: "
             << static_cast<int>(fre_override);
  return "Unknown";
}

std::string ActuationTargetToString(glic::mojom::ActuationTarget target) {
  switch (target) {
    case glic::mojom::ActuationTarget::kUnknown:
      return "kUnknown";
    case glic::mojom::ActuationTarget::kAgentDecides:
      return "kAgentDecides";
    case glic::mojom::ActuationTarget::kCurrentTab:
      return "kCurrentTab";
    case glic::mojom::ActuationTarget::kNewTab:
      return "kNewTab";
    case glic::mojom::ActuationTarget::kTargetSurface:
      return "kTargetSurface";
  }
  LOG(ERROR) << "Unexpected value for ActuationTarget: "
             << static_cast<int>(target);
  return "Unknown";
}

void LogGlicInvokeOptions(const GlicInvokeOptions& options,
                          bool auto_submit,
                          std::optional<bool> show_panel) {
  std::stringstream ss;

  std::visit(
      absl::Overload{
          [&ss](glic::mojom::InvocationSource source) {
            ss << "  source: " << InvocationSourceToString(source) << "\n";
          },
          [&ss](const glic::mojom::InvocationPayloadPtr& payload) {
            ss << "  payload: ";
            if (payload->is_universal_cart()) {
              ss << "UniversalCartPayload { serialized_metadata size: "
                 << payload->get_universal_cart()->serialized_metadata.size()
                 << " }";
            } else if (payload->is_experimental_triggering()) {
              ss << "ExperimentalTriggeringPayload { payment_metadata size: "
                 << payload->get_experimental_triggering()
                        ->payment_metadata.size()
                 << " }";
            } else if (payload->is_capture_region()) {
              ss << "CaptureRegionPayload { capture_region_handoff: "
                 << (payload->get_capture_region()->capture_region_handoff
                         ? "true"
                         : "false")
                 << " }";
            } else {
              ss << "Unknown Payload";
            }
            ss << "\n";
          }},
      options.source_or_payload);

  ss << "  auto_submit: " << (auto_submit ? "true" : "false") << "\n";

  if (show_panel.has_value()) {
    ss << "  show_panel: " << (show_panel.value() ? "true" : "false") << "\n";
  }

  if (!options.prompts.empty()) {
    std::vector<std::string> quoted_prompts;
    for (const auto& prompt : options.prompts) {
      quoted_prompts.push_back(base::StrCat({"\"", prompt, "\""}));
    }
    ss << "  prompts: [" << base::JoinString(quoted_prompts, ", ") << "]\n";
  }

  if (options.disable_zss) {
    ss << "  disable_zss: true\n";
  }

  if (options.feature_mode &&
      *options.feature_mode != glic::mojom::FeatureMode::kUnspecified) {
    ss << "  feature_mode: " << FeatureModeToString(*options.feature_mode)
       << "\n";
  }

  if (options.skill_id) {
    ss << "  skill_id: " << *options.skill_id << "\n";
  }

  if (options.error_message) {
    ss << "  error_message: " << *options.error_message << "\n";
  }

  if (options.timeout) {
    ss << "  timeout: " << options.timeout->InMilliseconds() << "ms\n";
  }

  if (options.supersede_if_in_progress) {
    ss << "  supersede_if_in_progress: true\n";
  }

  if (options.wait_for_panel_open) {
    ss << "  wait_for_panel_open: true\n";
  }

  if (options.fre_override != glic::mojom::FreOverride::kUnspecified) {
    ss << "  fre_override: " << FreOverrideToString(options.fre_override)
       << "\n";
  }

  std::vector<std::string> target_pieces;

  std::visit(
      absl::Overload{
          [&target_pieces](const DefaultSurface& surface) {
            if (surface.browser != nullptr) {
              target_pieces.push_back(base::StringPrintf(
                  "    surface: DefaultSurface { browser: %p }",
                  surface.browser.get()));
            }
          },
          [&target_pieces](const NewTab& new_tab) {
            target_pieces.push_back(base::StrCat(
                {"    surface: NewTab { window: ",
                 base::StringPrintf("%p", new_tab.window.get()),
                 ", open_in_foreground: ",
                 new_tab.open_in_foreground ? "true" : "false", " }"}));
          },
          [&target_pieces](const ExistingTab& existing_tab) {
            target_pieces.push_back(base::StrCat(
                {"    surface: ExistingTab { allow_windowless: ",
                 existing_tab.allow_windowless ? "true" : "false", " }"}));
          },
          [&target_pieces](const Floating& floating) {
            target_pieces.push_back("    surface: Floating {}");
          },
          [&target_pieces](const LastActiveOrNew& last_active_or_new) {
            target_pieces.push_back(base::StrCat(
                {"    surface: LastActiveOrNew { window: ",
                 base::StringPrintf("%p", last_active_or_new.window.get()),
                 ", open_in_foreground: ",
                 last_active_or_new.open_in_foreground ? "true" : "false",
                 ", activate_surface: ",
                 last_active_or_new.activate_surface ? "true" : "false",
                 " }"}));
          }},
      options.target.surface);

  std::visit(
      absl::Overload{
          [](const DefaultConversation&) {},
          [&target_pieces](const NewConversation&) {
            target_pieces.push_back("    conversation: NewConversation {}");
          },
          [&target_pieces](const ConversationId& conversation_id) {
            std::string id_str =
                base::StrCat({"    conversation: ConversationId { id: ",
                              conversation_id.conversation_id});
            if (conversation_id.turn_id) {
              base::StrAppend(&id_str, {", turn: ", *conversation_id.turn_id});
            }
            id_str += " }";
            target_pieces.push_back(id_str);
          },
          [&target_pieces](const InstanceId& instance_id) {
            target_pieces.push_back(base::StrCat(
                {"    conversation: InstanceId { id: ", instance_id.value(),
                 " }"}));
          }},
      options.target.conversation);

  std::visit(
      absl::Overload{
          [&target_pieces](glic::mojom::ActuationTarget actuation_target) {
            if (actuation_target !=
                glic::mojom::ActuationTarget::kAgentDecides) {
              target_pieces.push_back(
                  base::StrCat({"    actuation_target: ",
                                ActuationTargetToString(actuation_target)}));
            }
          },
          [&target_pieces](const actor::ActorSurfaceHandle& surface) {
            target_pieces.push_back(base::StrCat(
                {"    actuation_target: ActorSurfaceHandle { id: ",
                 base::NumberToString(surface.raw_value()), " }"}));
          }},
      options.target.actuation_target);

  if (!target_pieces.empty()) {
    ss << "  target: Target {\n"
       << base::JoinString(target_pieces, "\n") << "\n  }\n";
  }

  if (options.zss_config) {
    ss << "  zss_config: ZssConfig { ";
    if (options.zss_config->additional_content) {
      ss << "additional_content: \"" << *options.zss_config->additional_content
         << "\"";
    }
    ss << " }\n";
  }

  if (options.additional_context) {
    ss << "  additional_context: Yes (details omitted)\n";
  }

  LOG(WARNING) << "GlicInvokeOptions {\n" << ss.str() << "}";
}

mojom::GuestUrlPreset ToMojomGuestUrlPreset(prefs::GuestUrlPreset preset) {
  switch (preset) {
    case prefs::GuestUrlPreset::kDefault:
      return mojom::GuestUrlPreset::kDefault;
    case prefs::GuestUrlPreset::kAutopush:
      return mojom::GuestUrlPreset::kAutopush;
    case prefs::GuestUrlPreset::kStaging:
      return mojom::GuestUrlPreset::kStaging;
    case prefs::GuestUrlPreset::kPreprod:
      return mojom::GuestUrlPreset::kPreprod;
    case prefs::GuestUrlPreset::kProd:
      return mojom::GuestUrlPreset::kProd;
  }
}

prefs::GuestUrlPreset FromMojomGuestUrlPreset(mojom::GuestUrlPreset preset) {
  switch (preset) {
    case mojom::GuestUrlPreset::kDefault:
      return prefs::GuestUrlPreset::kDefault;
    case mojom::GuestUrlPreset::kAutopush:
      return prefs::GuestUrlPreset::kAutopush;
    case mojom::GuestUrlPreset::kStaging:
      return prefs::GuestUrlPreset::kStaging;
    case mojom::GuestUrlPreset::kPreprod:
      return prefs::GuestUrlPreset::kPreprod;
    case mojom::GuestUrlPreset::kProd:
      return prefs::GuestUrlPreset::kProd;
  }
}

mojom::GuestUrlPreset GetActiveGuestUrlPreset(
    const PrefService* profile_prefs) {
  if (!profile_prefs) {
    return mojom::GuestUrlPreset::kDefault;
  }
  const int preset_value =
      profile_prefs->GetInteger(prefs::kGlicGuestUrlPresetType);
  if (preset_value < 0 ||
      preset_value > std::to_underlying(prefs::GuestUrlPreset::kMaxValue)) {
    return mojom::GuestUrlPreset::kDefault;
  }
  return ToMojomGuestUrlPreset(
      static_cast<prefs::GuestUrlPreset>(preset_value));
}

std::vector<mojom::LocaleOptionPtr> BuildAvailableUiLocales() {
  std::vector<mojom::LocaleOptionPtr> options;
  base::flat_set<std::string> seen_codes;
  for (const std::string& locale : l10n_util::GetUserFacingUILocaleList()) {
    std::string google_code = google_util::GetGoogleLocale(locale);
    if (!seen_codes.insert(google_code).second) {
      continue;
    }
    std::u16string display_name =
        l10n_util::GetDisplayNameForLocale(locale, "en", /*is_for_ui=*/false);
    auto option = mojom::LocaleOption::New();
    option->code = std::move(google_code);
    option->label =
        display_name.empty() ? option->code : base::UTF16ToUTF8(display_name);
    // `GetDisplayNameForLocale()` already appends " (<code>)" for
    // `ENABLE_PSEUDOLOCALES` entries; strip it so the UI doesn't render it
    // twice.
    std::string code_suffix = " (" + option->code + ")";
    if (option->label.ends_with(code_suffix)) {
      option->label.resize(option->label.size() - code_suffix.size());
    }
    options.push_back(std::move(option));
  }
  std::ranges::sort(options, {}, [](const mojom::LocaleOptionPtr& option) {
    return option->label;
  });
  return options;
}

}  // namespace

GlicInternalsPageHandler::GlicInternalsPageHandler(
    content::WebContents* webui_contents,
    mojo::PendingReceiver<glic::mojom::InternalsPageHandler> receiver)
    : webui_contents_(webui_contents),
      browser_context_(webui_contents->GetBrowserContext()),
      receiver_(this, std::move(receiver)) {}

GlicInternalsPageHandler::~GlicInternalsPageHandler() = default;

GlicKeyedService* GlicInternalsPageHandler::GetGlicService() {
  return GlicKeyedServiceFactory::GetGlicKeyedService(browser_context_);
}

void GlicInternalsPageHandler::GetInternalsDataPayload(
    GetInternalsDataPayloadCallback callback) {
  mojom::InternalsDataPayloadPtr payload = mojom::InternalsDataPayload::New();

  GlicKeyedService* glic_service = GetGlicService();
  payload->enablement = BuildProfileEnablement(
      browser_context_, (glic_service && glic_service->HasActorPolicyChecker())
                            ? &glic_service->actor_policy_checker()
                            : nullptr);

  Profile* profile = Profile::FromBrowserContext(browser_context_);

  mojom::ConfigInfoPtr config = mojom::ConfigInfo::New();
  config->guest_url = GetGuestURL(browser_context_);
  GURL unlocalized_guest_url =
      GetGlicProviderSpec(profile).GetUnlocalizedGuestUrl(profile);
  std::string explicit_hl;
  if (net::GetValueForKeyInQuery(unlocalized_guest_url, "hl", &explicit_hl)) {
    config->guest_url_explicit_locale = std::move(explicit_hl);
  }

  config->guest_url_preset = GetActiveGuestUrlPreset(profile->GetPrefs());
  const GlicProviderSpec& provider_spec = GetGlicProviderSpec(profile);
  if (provider_spec.SupportsFeature(GlicFeature::kGuestUrlPresetControls)) {
    const auto* command_line = base::CommandLine::ForCurrentProcess();
    const bool overridden_by_command_line =
        command_line->HasSwitch(::switches::kGlicGuestURL);
    config->guest_url_overridden_by_command_line = overridden_by_command_line;
    if (!overridden_by_command_line) {
      const GURL latched_base_url =
          provider_spec.GetUnlocalizedGuestUrl(/*profile=*/nullptr);
      const GURL configured_base_url =
          ResolveGuestUrlPreset(profile, /*log_warning=*/false)
              .value_or(GURL(features::kGlicGuestURL.Get()));
      config->guest_url_restart_required =
          latched_base_url != configured_base_url;
    }
  }
  PrefService* local_state = g_browser_process->local_state();
  if (local_state) {
    config->autopush_guest_url =
        GURL(local_state->GetString(prefs::kGlicGuestUrlPresetAutopush));
    config->staging_guest_url =
        GURL(local_state->GetString(prefs::kGlicGuestUrlPresetStaging));
    config->preprod_guest_url =
        GURL(local_state->GetString(prefs::kGlicGuestUrlPresetPreprod));
    config->prod_guest_url =
        GURL(local_state->GetString(prefs::kGlicGuestUrlPresetProd));
    config->web_continuity_originating_host_url = GURL(local_state->GetString(
        prefs::kGlicWebContinuityOriginatingHostUrlPreset));
    config->ui_locale_override =
        local_state->GetString(prefs::kGlicUiLocaleOverride);
  }
  config->available_ui_locales = BuildAvailableUiLocales();
  config->guest_url_query_params = std::string(
      ApplyGuestUrlQueryParams(browser_context_, GURL("https://example.com"))
          .query());

  payload->show_error_allowed =
      profile->GetPrefs()->GetBoolean(prefs::kGlicShowErrorAllowed);

  payload->supported_features =
      GetSupportedFeatures(GetGlicProviderSpec(profile));

  if (g_browser_process->local_state()) {
    payload->hotkey_global_scope_migrated_v2 =
        g_browser_process->local_state()->GetInteger(
            prefs::kGlicDefaultHotkeyScope) !=
        std::to_underlying(prefs::DefaultHotkeyScope::kNotMigrated);
  }

  payload->config = std::move(config);

  mojom::InternalsDebugInfoPtr debug_info = mojom::InternalsDebugInfo::New();

  // Populate partial WebClientInitialState
  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  // Feature flags
  debug_info->glic_actor_feature_enabled = state->enable_act_in_focused_tab;
  debug_info->glic_rollout_feature_enabled =
      base::FeatureList::IsEnabled(features::kGlicRollout);
  debug_info->glic_tiered_rollout_feature_enabled =
      base::FeatureList::IsEnabled(features::kGlicTieredRollout);
  debug_info->glic_tiered_rollout_v2_feature_enabled =
      base::FeatureList::IsEnabled(features::kGlicTieredRolloutV2);
  debug_info->glic_subscription_benefits_eligibility_feature_enabled =
      base::FeatureList::IsEnabled(
          features::kGlicSubscriptionBenefitsEligibility);

  // Platform and form factor
  debug_info->platform = state->platform;
  debug_info->form_factor = state->form_factor;

  // WebClientInitialState fields (browser and user settings)
  base::flat_map<std::string, bool> boolean_settings;

  boolean_settings["Microphone Permission Enabled"] =
      state->microphone_permission_enabled;
  boolean_settings["Location Permission Enabled"] =
      state->location_permission_enabled;
  boolean_settings["Tab Context Permission Enabled"] =
      state->tab_context_permission_enabled;
  boolean_settings["OS Location Permission Enabled"] =
      state->os_location_permission_enabled;

  boolean_settings["Zero State Suggestions Enabled"] =
      state->enable_zero_state_suggestions;
  boolean_settings["Cached Get User Profile Info Enabled"] =
      state->enable_cached_get_user_profile_info;
  boolean_settings["Scroll To Enabled"] = state->enable_scroll_to;
  boolean_settings["Default Tab Context Setting Feature Enabled"] =
      state->enable_default_tab_context_setting_feature;
  boolean_settings["Default Tab Context Setting Enabled"] =
      state->default_tab_context_setting_enabled;
  boolean_settings["Closed Captioning Setting Enabled"] =
      state->closed_captioning_setting_enabled;
  boolean_settings["Maybe Refresh User Status Enabled"] =
      state->enable_maybe_refresh_user_status;
  boolean_settings["Get Context Actor Enabled"] =
      state->enable_get_context_actor;
  boolean_settings["Web Actuation Setting Feature Enabled"] =
      state->enable_web_actuation_setting_feature;

  boolean_settings["Get Page Metadata Enabled"] =
      state->enable_get_page_metadata;
  boolean_settings["Capture Region Enabled"] = state->enable_capture_region;
  boolean_settings["Can Act on Web"] = state->can_act_on_web;

  boolean_settings["Activate Tab Enabled"] = state->enable_activate_tab;
  boolean_settings["Get Tab by ID Enabled"] = state->enable_get_tab_by_id;
  boolean_settings["Open Password Manager Settings Page Enabled"] =
      state->enable_open_password_manager_settings_page;
  boolean_settings["Open Contact Info Settings Page Enabled"] =
      state->enable_open_contact_info_settings_page;
  boolean_settings["Skills Feature Enabled"] = state->enable_skills;
  boolean_settings["Get Tab Favicon by ID Enabled"] =
      state->enable_get_tab_favicon_by_id;
  boolean_settings["Process Counter Abuse Verdict Enabled"] =
      state->enable_process_counter_abuse_verdict;

  debug_info->boolean_settings = std::move(boolean_settings);
  debug_info->hotkey =
      base::UTF16ToUTF8(LocalHotkeyManager::GetConfigurableAccelerator(
                            LocalHotkeyManager::Command::kPanelToggle)
                            .GetShortcutText());

  // Locale and country settings
  if (auto* startup_data = g_browser_process->startup_data()) {
    debug_info->locale = base::ToLowerASCII(startup_data->actual_locale());
  }
  debug_info->permanent_country_code =
      base::ToLowerASCII(variations::GetCurrentCountryCode(
          g_browser_process->variations_service()));
  if (g_browser_process->variations_service()) {
    debug_info->session_country_code = base::ToLowerASCII(
        g_browser_process->variations_service()->GetLatestCountry());
  }

  // Additional enablement checks from GlicEnabling::ProfileEnablement
  GlicEnabling::ProfileEnablement enablement =
      GlicEnabling::EnablementForProfile(profile);
  debug_info->system_requirement_met = enablement.system_requirement_met;
  debug_info->os_version_supported = enablement.os_version_supported;
  debug_info->anchor_entrypoint_override_active =
      enablement.anchor_entrypoint_override_active;
  debug_info->primary_account_needs_signed_in =
      enablement.primary_account_needs_signed_in;

  std::string dogfood_status = "No";
  auto* variations_service = g_browser_process->variations_service();
  if (variations_service && variations_service->IsLikelyDogfoodClient()) {
    if (base::FeatureList::IsEnabled(features::kGlicIgnoreDogfoodClient)) {
      dogfood_status = "Yes (Ignored via kGlicIgnoreDogfoodClient)";
    } else {
      dogfood_status = "Yes";
    }
  }
  debug_info->dogfood_status = dogfood_status;

  payload->debug_info = std::move(debug_info);

  auto tiered_rollout_info = mojom::TieredRolloutInfo::New();
  const bool use_subscription_benefits = base::FeatureList::IsEnabled(
      features::kGlicSubscriptionBenefitsEligibility);
  subscription_eligibility::SubscriptionEligibilityService*
      subscription_eligibility_service = subscription_eligibility::
          SubscriptionEligibilityServiceFactory::GetForProfile(profile);
  base::flat_set<std::string> subscription_benefits;
  if (subscription_eligibility_service) {
    tiered_rollout_info->ai_subscription_tier =
        subscription_eligibility_service->GetAiSubscriptionTier();
    subscription_benefits =
        subscription_eligibility_service->GetSubscriptionBenefits();
  }
  tiered_rollout_info->is_eligible_for_tiered_rollout_v1 =
      base::FeatureList::IsEnabled(features::kGlicTieredRollout) &&
      profile->GetPrefs()->GetBoolean(prefs::kGlicRolloutEligibility);
  tiered_rollout_info->is_eligible_for_tiered_rollout_v2 =
      base::FeatureList::IsEnabled(features::kGlicTieredRolloutV2) &&
      subscription_eligibility_service &&
      features::GetGlicTieredRolloutV2EligibleTiers().contains(
          subscription_eligibility_service->GetAiSubscriptionTier());
  tiered_rollout_info->is_eligible_for_benefit_based_rollout =
      use_subscription_benefits && subscription_eligibility_service &&
      features::HasAnyEligibleGlicBenefit(subscription_benefits,
                                          features::GetGlicEligibleBenefits());
  tiered_rollout_info->is_eligible_overall =
      GlicEnabling::IsEligibleForGlicTieredRollout(profile);
  tiered_rollout_info->glic_rollout_eligibility_pref =
      profile->GetPrefs()->GetBoolean(prefs::kGlicRolloutEligibility);
  tiered_rollout_info->tiered_rollout_v2_eligible_tiers =
      features::kGlicTieredRolloutV2EligibleTiers.Get();
  tiered_rollout_info->subscription_benefits.assign_range(
      subscription_benefits);
  tiered_rollout_info->eligible_benefits =
      features::kGlicEligibleBenefits.Get();
  tiered_rollout_info->actor_eligible_benefits =
      features::kGlicActorEligibleBenefits.Get();

  std::string sync_status = "Sync Service Not Found";
  if (syncer::SyncService* sync_service =
          SyncServiceFactory::GetForProfile(profile)) {
    if (!sync_service->IsEngineInitialized()) {
      sync_status = "Sync Engine Not Initialized";
    } else {
      switch (
          sync_service->GetDownloadStatusFor(syncer::DataType::PREFERENCES)) {
        case syncer::SyncService::DataTypeDownloadStatus::kWaitingForUpdates:
          sync_status = "Waiting for Updates / Syncing";
          break;
        case syncer::SyncService::DataTypeDownloadStatus::kUpToDate:
          sync_status = "Up to Date (Successfully Synced)";
          break;
        case syncer::SyncService::DataTypeDownloadStatus::kError:
          sync_status = "Error (Sync Failed)";
          break;
      }
    }
    if (sync_service->GetAuthError().IsPersistentError()) {
      sync_status +=
          " (Auth Error: " + sync_service->GetAuthError().ToString() + ")";
    }
  }
  tiered_rollout_info->preference_sync_status = sync_status;

  payload->tiered_rollout_info = std::move(tiered_rollout_info);

  payload->provider = GetGlicProviderSpec(profile).GetProviderKey(
                          GlicProviderKeyPasskeyProvider::GetPassKey()) ==
                              GlicProviderKey::Gemini()
                          ? mojom::GlicProviderType::kGemini
                          : mojom::GlicProviderType::kGeminiEnterprise;

  std::move(callback).Run(std::move(payload));
}

void GlicInternalsPageHandler::SetGuestUrlPreset(
    mojom::GuestUrlPreset preset,
    SetGuestUrlPresetCallback callback) {
  if (!mojom::IsKnownEnumValue(preset)) {
    receiver_.ReportBadMessage("Invalid GuestUrlPreset value.");
    return;
  }
  Profile* profile = Profile::FromBrowserContext(browser_context_);
  profile->GetPrefs()->SetInteger(
      prefs::kGlicGuestUrlPresetType,
      std::to_underlying(FromMojomGuestUrlPreset(preset)));
  std::move(callback).Run();
}

void GlicInternalsPageHandler::SetGuestUrlPresets(
    const GURL& autopush_url,
    const GURL& staging_url,
    const GURL& preprod_url,
    const GURL& prod_url,
    SetGuestUrlPresetsCallback callback) {
  for (const GURL* url :
       {&autopush_url, &staging_url, &preprod_url, &prod_url}) {
    if (!url->is_empty() && (!url->is_valid() || !url->SchemeIsHTTPOrHTTPS())) {
      receiver_.ReportBadMessage(
          "Guest URL preset must be empty or use HTTP/HTTPS.");
      return;
    }
  }
  if (PrefService* local_state = g_browser_process->local_state()) {
    local_state->SetString(prefs::kGlicGuestUrlPresetAutopush,
                           autopush_url.spec());
    local_state->SetString(prefs::kGlicGuestUrlPresetStaging,
                           staging_url.spec());
    local_state->SetString(prefs::kGlicGuestUrlPresetPreprod,
                           preprod_url.spec());
    local_state->SetString(prefs::kGlicGuestUrlPresetProd, prod_url.spec());
  }
  std::move(callback).Run();
}
void GlicInternalsPageHandler::GetOpenTabs(GetOpenTabsCallback callback) {
  std::vector<std::string> tab_titles;
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(webui_contents_);
  if (tab) {
    BrowserWindowInterface* current_browser = tab->GetBrowserWindowInterface();
    if (current_browser) {
      TabListInterface* tab_list = TabListInterface::From(current_browser);
      if (tab_list) {
        for (int i = 0; i < tab_list->GetTabCount(); ++i) {
          tabs::TabInterface* t = tab_list->GetTab(i);
          if (t) {
            tab_titles.push_back(base::UTF16ToUTF8(t->GetTitle()));
          }
        }
      }
    }
  }
  std::move(callback).Run(std::move(tab_titles));
}

void GlicInternalsPageHandler::TriggerInvokeFromInternalsAction(
    mojom::TriggerInvokeFromInternalsOptionsPtr mojo_options,
    TriggerInvokeFromInternalsActionCallback callback) {
  GlicKeyedService* service = GetGlicService();
  if (!service) {
    std::move(callback).Run(false, "No GlicKeyedService available.");
    return;
  }

  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(webui_contents_);
  if (!tab) {
    std::move(callback).Run(false, "No active tab found.");
    return;
  }

  GlicInvokeOptions options =
      mojo_options->payload && mojo_options->payload->is_universal_cart()
          ? GlicInvokeOptions(mojom::InvocationPayload::NewUniversalCart(
                mojom::UniversalCartPayload::New(
                    std::move(mojo_options->payload->get_universal_cart()
                                  ->serialized_metadata))))
          : GlicInvokeOptions(mojo_options->invocation_source);
  options.prompts = std::move(mojo_options->prompts);

  if (mojo_options->conversation->is_new_conversation()) {
    options.target.conversation = NewConversation();
  } else if (mojo_options->conversation->is_conversation_id()) {
    options.target.conversation = ConversationId{
        mojo_options->conversation->get_conversation_id(), std::nullopt};
  } else {
    options.target.conversation = DefaultConversation();
  }

  options.feature_mode = mojo_options->feature_mode;
  options.disable_zss = mojo_options->disable_zss;
  if (mojo_options->zss_additional_content) {
    options.zss_config =
        ZssConfig(std::move(mojo_options->zss_additional_content));
  }
  options.skill_id = std::move(mojo_options->skill_id);
  options.error_message = std::move(mojo_options->error_message);
  options.timeout = mojo_options->timeout;
  options.supersede_if_in_progress = mojo_options->supersede_if_in_progress;
  options.fre_override = mojo_options->fre_override;
  options.wait_for_panel_open = mojo_options->wait_for_panel_open;
  if (mojo_options->focus_on_show.has_value()) {
    options.focus_on_show = mojo_options->focus_on_show.value();
  }
  switch (mojo_options->fre_completion_wait_mode) {
    case mojom::FreCompletionWaitMode::kDefault:
      options.fre_completion_wait_mode = FreCompletionWaitMode::kDefault;
      break;
    case mojom::FreCompletionWaitMode::kNever:
      options.fre_completion_wait_mode = FreCompletionWaitMode::kNever;
      break;
    case mojom::FreCompletionWaitMode::kAlways:
      options.fre_completion_wait_mode = FreCompletionWaitMode::kAlways;
      break;
  }
  options.target.actuation_target = mojo_options->actuation_target;

  if (mojo_options->headless_actuation &&
      mojo_options->actuation_target ==
          glic::mojom::ActuationTarget::kTargetSurface) {
    auto* actor_service = actor::ActorKeyedService::Get(browser_context_);
    if (!actor_service) {
      std::move(callback).Run(false, "No ActorKeyedService available.");
      return;
    }
    headless_surface_.emplace(actor_service->CreateHeadlessActorSurface());
    options.target.actuation_target = headless_surface_->actor_surface_handle();
  }

  auto split_callback = base::SplitOnceCallback(std::move(callback));

  options.on_success = base::BindOnce(
      &GlicInternalsPageHandler::OnInvokeSuccess,
      weak_ptr_factory_.GetWeakPtr(), std::move(split_callback.first),
      mojo_options->take_screenshot, std::move(mojo_options->key_config));

  options.on_error = base::BindOnce(
      [](TriggerInvokeFromInternalsActionCallback cb, GlicInvokeError error) {
        std::move(cb).Run(false, std::string(GlicInvokeErrorToString(error)));
      },
      std::move(split_callback.second));

  BrowserWindowInterface* current_browser = tab->GetBrowserWindowInterface();
  if (mojo_options->surface->is_default_surface()) {
    options.target.surface = DefaultSurface{current_browser};
  } else if (mojo_options->surface->is_new_tab()) {
    NewTab new_tab{current_browser};
    new_tab.open_in_foreground =
        mojo_options->surface->get_new_tab()->open_in_foreground;
    options.target.surface = new_tab;
  }

  if (mojo_options->specific_tab_index.has_value()) {
    int32_t index = mojo_options->specific_tab_index.value();
    TabListInterface* tab_list = TabListInterface::From(current_browser);
    if (tab_list && index >= 0 && index < tab_list->GetTabCount()) {
      tabs::TabInterface* target_tab = tab_list->GetTab(index);
      if (target_tab) {
        options.target.surface = ExistingTab{target_tab->GetHandle()};
      }
    }
  }

  if (mojo_options->specific_tabs_to_share_indices.has_value()) {
    std::vector<tabs::TabHandle> tabs_to_pin;
    TabListInterface* tab_list = TabListInterface::From(current_browser);
    if (tab_list) {
      for (int32_t index :
           mojo_options->specific_tabs_to_share_indices.value()) {
        if (index >= 0 && index < tab_list->GetTabCount()) {
          tabs::TabInterface* target_tab = tab_list->GetTab(index);
          if (target_tab &&
              std::find(tabs_to_pin.begin(), tabs_to_pin.end(),
                        target_tab->GetHandle()) == tabs_to_pin.end()) {
            tabs_to_pin.push_back(target_tab->GetHandle());
          }
        }
      }
    }
    if (!tabs_to_pin.empty()) {
      options.tab_sharing = TabSharingOptions(std::move(tabs_to_pin),
                                              GlicPinTrigger::kContextMenu);
    }
  }

  LogGlicInvokeOptions(options, mojo_options->auto_submit,
                       mojo_options->show_panel);

  if (mojo_options->auto_submit) {
    GlicInvokeWithAutoSubmitOptions auto_submit_options;
    if (mojo_options->show_panel.has_value()) {
      auto_submit_options.show_panel = mojo_options->show_panel.value();
    }
    active_test_instance_ =
        service
            ->InvokeWithAutoSubmit(
                InvokeWithAutoSubmitPasskeyProvider::GetPassKey(),
                std::move(options), std::move(auto_submit_options))
            .instance();
  } else {
    active_test_instance_ = service->Invoke(std::move(options)).instance();
  }
}

void GlicInternalsPageHandler::OnInvokeSuccess(
    TriggerInvokeFromInternalsActionCallback callback,
    bool take_screenshot,
    mojom::ScreenshotTestKeyConfigurationPtr key_config) {
  if (take_screenshot && active_test_instance_) {
    if (GlicExperimentalTriggeringManager* triggering_manager =
            active_test_instance_->GetExperimentalTriggeringManager()) {
      if (!key_config || key_config->public_key.empty() ||
          key_config->auth_secret.empty()) {
        VLOG(5) << "Failed to take screenshot: key_config is empty or missing "
                   "fields.";
        std::move(callback).Run(false,
                                "key_config is empty or missing fields.");
        return;
      }
      std::string decoded_public_key;
      if (!base::Base64Decode(key_config->public_key, &decoded_public_key)) {
        VLOG(5) << "Failed to Base64 decode public key.";
        std::move(callback).Run(false, "Failed to Base64 decode public key.");
        return;
      }

      std::vector<uint8_t> public_key(decoded_public_key.begin(),
                                      decoded_public_key.end());
      std::vector<uint8_t> auth_secret(key_config->auth_secret.begin(),
                                       key_config->auth_secret.end());

      triggering_manager->CaptureAndUploadEncryptedScreenshot(
          public_key, auth_secret,
          base::BindOnce([](base::expected<std::string,
                                           ScreenshotResult::Status> result) {
            if (result.has_value() && !result.value().empty()) {
              VLOG(5) << "CaptureAndUploadEncryptedScreenshot "
                         "success, token: "
                      << result.value();
            } else {
              VLOG(5)
                  << "CaptureAndUploadEncryptedScreenshot failed with status: "
                  << static_cast<int>(
                         !result.has_value()
                             ? result.error()
                             : ScreenshotResult::Status::kErrorServer);
            }
          }));
    }
  }
  std::move(callback).Run(true, "");
}

void GlicInternalsPageHandler::SetWebContinuityOriginatingHostUrlPreset(
    const GURL& web_continuity_originating_host_url) {
  g_browser_process->local_state()->SetString(
      prefs::kGlicWebContinuityOriginatingHostUrlPreset,
      web_continuity_originating_host_url.spec());
}

void GlicInternalsPageHandler::SetShowErrorAllowed(bool allowed) {
  Profile::FromBrowserContext(browser_context_)
      ->GetPrefs()
      ->SetBoolean(prefs::kGlicShowErrorAllowed, allowed);
}

void GlicInternalsPageHandler::ShowExperimentalOptIn() {
  GlicKeyedService* service = GetGlicService();
  if (!service) {
    return;
  }

  content::WebContents* target_contents =
      base::FeatureList::IsEnabled(
          features::kGlicExperimentalTriggeringOptInTabFocus)
          ? service->opt_in_controller().GetOrCreateSuitableWebContents()
          : webui_contents_.get();

  service->opt_in_controller().ShowDialog(target_contents, base::DoNothing());
}

void GlicInternalsPageHandler::RevokeExperimentalTriggeringConsent() {
  if (auto* service = GetGlicService()) {
    service->enabling().SetExperimentalTriggeringEnabled(false);
  }
}

void GlicInternalsPageHandler::RevokeGlicConsent() {
  // Resets the FRE of the provider the profile is latched to (e.g. the GEiC FRE
  // for the current GE instance), including that FRE's side effects.
  Profile* profile = Profile::FromBrowserContext(browser_context_);
  GetGlicProviderSpec(profile).GetFreStore().ResetForDebugging(profile);
}

void GlicInternalsPageHandler::RevokeActuationConsent() {
  if (auto* service = GetGlicService()) {
    service->enabling().SetUserEnabledActuationOnWeb(false);
  }
}

void GlicInternalsPageHandler::SetHotkeyGlobalScopeMigratedV2(bool migrated) {
  if (PrefService* local_state = g_browser_process->local_state()) {
    if (migrated) {
      local_state->SetInteger(
          prefs::kGlicDefaultHotkeyScope,
          std::to_underlying(prefs::DefaultHotkeyScope::kGlobal));
    } else {
      local_state->SetInteger(
          prefs::kGlicDefaultHotkeyScope,
          std::to_underlying(prefs::DefaultHotkeyScope::kNotMigrated));
      local_state->ClearPref(prefs::kGlicHotkeyGlobalScopeEnabled);
    }
  }
}

void GlicInternalsPageHandler::SetUiLocaleOverride(
    const std::string& locale,
    SetUiLocaleOverrideCallback callback) {
  PrefService* local_state = g_browser_process->local_state();
  if (!local_state) {
    std::move(callback).Run(false);
    return;
  }
  std::string_view trimmed = base::TrimWhitespaceASCII(locale, base::TRIM_ALL);
  if (trimmed.empty()) {
    local_state->ClearPref(prefs::kGlicUiLocaleOverride);
    std::move(callback).Run(true);
    return;
  }

  for (char c : trimmed) {
    if (!base::IsAsciiAlphaNumeric(c) && c != '-' && c != '_') {
      std::move(callback).Run(false);
      return;
    }
  }

  std::optional<base::i18n::LanguageTag> tag =
      base::i18n::GetLanguageTagFromString(trimmed);
  if (!tag.has_value() || tag->tag_string() == "und") {
    std::move(callback).Run(false);
    return;
  }

  base::i18n::LanguageTag google_locale = google_util::GetGoogleLocale(*tag);
  local_state->SetString(prefs::kGlicUiLocaleOverride,
                         google_locale.tag_string());
  std::move(callback).Run(true);
}

void GlicInternalsPageHandler::SetGuestUrlQueryParams(
    const std::string& query_params) {
  SetGuestUrlQueryParamsFromString(browser_context_, query_params);
}

void GlicInternalsPageHandler::RestartBrowser() {
  RestartBrowserNow();
}

}  // namespace glic
