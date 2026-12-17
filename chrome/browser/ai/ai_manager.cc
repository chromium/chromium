// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ai/ai_manager.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/strings/stringprintf.h"
#include "base/types/expected.h"
#include "base/types/optional_ref.h"
#include "base/types/pass_key.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/ai/ai_context_bound_object.h"
#include "chrome/browser/ai/ai_context_bound_object_set.h"
#include "chrome/browser/ai/ai_language_model.h"
#include "chrome/browser/ai/ai_proofreader.h"
#include "chrome/browser/ai/ai_rewriter.h"
#include "chrome/browser/ai/ai_semantic_embedder.h"
#include "chrome/browser/ai/ai_semantic_embedder_service_launcher.h"
#include "chrome/browser/ai/ai_summarizer.h"
#include "chrome/browser/ai/ai_writer.h"
#include "chrome/browser/ai/semantic_embedder_spaces.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/optimization_guide/model_execution/optimization_guide_global_state.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "components/language/core/common/locale_util.h"
#include "components/on_device_ai/ai_utils.h"
#include "components/optimization_guide/core/delivery/model_util.h"
#include "components/optimization_guide/core/feature_registry/feature_keys.h"
#include "components/optimization_guide/core/model_execution/model_broker_client.h"
#include "components/optimization_guide/core/model_execution/on_device_capability.h"
#include "components/optimization_guide/core/model_execution/on_device_features.h"
#include "components/optimization_guide/core/model_execution/on_device_prefs.h"
#include "components/optimization_guide/proto/common_types.pb.h"
#include "components/optimization_guide/proto/feature_configs.pb.h"
#include "components/optimization_guide/proto/features/prompt_api.pb.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/common/page_visibility_state.h"
#include "mojo/public/cpp/base/proto_wrapper.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote_set.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom.h"
#include "services/on_device_model/public/cpp/buildflags.h"
#include "services/on_device_model/public/cpp/capabilities.h"
#include "services/on_device_model/public/cpp/features.h"
#include "services/on_device_model/public/mojom/download_observer.mojom.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/mojom/ai/ai_common.mojom.h"
#include "third_party/blink/public/mojom/ai/ai_decision_model.mojom.h"
#include "third_party/blink/public/mojom/ai/ai_language_model.mojom.h"
#include "third_party/blink/public/mojom/ai/ai_manager.mojom.h"
#include "third_party/blink/public/mojom/ai/ai_proofreader.mojom.h"
#include "third_party/blink/public/mojom/ai/ai_rewriter.mojom.h"
#include "third_party/blink/public/mojom/ai/ai_semantic_embedder.mojom.h"
#include "third_party/blink/public/mojom/ai/ai_writer.mojom.h"
#include "third_party/blink/public/mojom/ai/model_streaming_responder.mojom.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom-shared.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ai/ai_embedding_gemma_v1_decision_model.h"
#include "chrome/browser/ai/ai_language_model_decision_model.h"
#include "chrome/browser/ai/ai_laya_decision_model.h"
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(USE_ON_DEVICE_MODEL_SERVICE) && BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "chrome/browser/ai/ai_page_action_controller.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#endif

using blink::mojom::AILanguageCodePtr;

namespace {

constexpr float kDefaultMaxTemperature = 2.0f;
constexpr uint32_t kMinTopK = 1;
constexpr float kMinTemperature = 0.0f;

constexpr float kMostPredictableTemperature = 0.0f;
constexpr uint32_t kMostPredictableTopK = 1;

constexpr float kPredictableTemperature = 0.3f;
constexpr uint32_t kPredictableTopK = 32;

constexpr float kSlightlyPredictableTemperature = 0.7f;
constexpr uint32_t kSlightlyPredictableTopK = 64;

constexpr float kBalancedTemperature = 1.0f;
constexpr uint32_t kBalancedTopK = 64;

constexpr float kSlightlyCreativeTemperature = 1.1f;
constexpr uint32_t kSlightlyCreativeTopK = 72;

constexpr float kCreativeTemperature = 1.15f;
constexpr uint32_t kCreativeTopK = 80;

constexpr float kMostCreativeTemperature = 1.2f;
constexpr uint32_t kMostCreativeTopK = 100;

const char kUnsupportedLanguageError[] =
    "Unsupported %s API languages were specified, and the request was aborted. "
    "API calls must only specify supported languages to ensure successful "
    "processing and guarantee output characteristics. Please only specify "
    "supported language codes: [%s]";
const char kEmptyOutputLanguageWarning[] =
    "No output language was specified in a %s API request. An output language "
    "should be specified to ensure optimal output quality and properly attest "
    "to output safety. Please specify a supported output language code: [%s]";
const char kExperimentalLanguageWarning[] =
    "The specified languages are experimental in %s API and output quality "
    "cannot be guaranteed. The supported language codes are: [%s]";
const char kSpeedPreferenceMarkdownWarning[] =
    "The 'speed' performance preference utilizes a model with limited support "
    "for 'markdown' format.";
const char kOnDeviceAiSettingsDisabledWarning[] =
    "On-device AI is disabled in Chrome settings. To use Built-In AI APIs, "
    "enable \"On-device AI\" in chrome://settings/ai.";

const char kModelVersionParam[] = "model_version";

blink::mojom::ModelAvailabilityCheckResult
ConvertModelNotSupportedReasonToModelAvailabilityCheckResult(
    std::optional<optimization_guide::mojom::ModelNotSupportedDetailedReason>
        reason) {
  if (!reason.has_value()) {
    return blink::mojom::ModelAvailabilityCheckResult::kUnavailableUnknown;
  }

  switch (reason.value()) {
    case optimization_guide::mojom::ModelNotSupportedDetailedReason::
        kFeatureNotEnabled:
      return blink::mojom::ModelAvailabilityCheckResult::
          kUnavailableFeatureNotEnabled;
    case optimization_guide::mojom::ModelNotSupportedDetailedReason::
        kGpuBlocked:
      return blink::mojom::ModelAvailabilityCheckResult::kUnavailableGpuBlocked;
    case optimization_guide::mojom::ModelNotSupportedDetailedReason::
        kTooManyRecentCrashes:
      return blink::mojom::ModelAvailabilityCheckResult::
          kUnavailableTooManyRecentCrashes;
    case optimization_guide::mojom::ModelNotSupportedDetailedReason::
        kSafetyConfigNotAvailableForFeature:
      return blink::mojom::ModelAvailabilityCheckResult::
          kUnavailableSafetyConfigNotAvailableForFeature;
    case optimization_guide::mojom::ModelNotSupportedDetailedReason::
        kFeatureExecutionNotEnabled:
      return blink::mojom::ModelAvailabilityCheckResult::
          kUnavailableFeatureExecutionNotEnabled;
    case optimization_guide::mojom::ModelNotSupportedDetailedReason::
        kValidationFailed:
      return blink::mojom::ModelAvailabilityCheckResult::
          kUnavailableValidationFailed;
    case optimization_guide::mojom::ModelNotSupportedDetailedReason::
        kModelNotEligible:
      return blink::mojom::ModelAvailabilityCheckResult::
          kUnavailableModelNotEligible;
    case optimization_guide::mojom::ModelNotSupportedDetailedReason::
        kInsufficientDiskSpace:
      return blink::mojom::ModelAvailabilityCheckResult::
          kUnavailableInsufficientDiskSpace;
    case optimization_guide::mojom::ModelNotSupportedDetailedReason::
        kInsufficientDiskSpaceForCaches:
      return blink::mojom::ModelAvailabilityCheckResult::
          kUnavailableInsufficientDiskSpaceForCaches;
    case optimization_guide::mojom::ModelNotSupportedDetailedReason::
        kMeteredNetwork:
      return blink::mojom::ModelAvailabilityCheckResult::
          kUnavailableMeteredNetwork;
    case optimization_guide::mojom::ModelNotSupportedDetailedReason::
        kModelAdaptationNotAvailable:
      return blink::mojom::ModelAvailabilityCheckResult::
          kUnavailableModelAdaptationNotAvailable;
  }

  NOTREACHED();
}

blink::mojom::ModelAvailabilityCheckResult
ConvertModelEligibilityReasonToModelAvailabilityCheckResult(
    const optimization_guide::mojom::ModelUnavailableInfoPtr&
        unavailable_info) {
  if (!unavailable_info) {
    return blink::mojom::ModelAvailabilityCheckResult::kAvailable;
  }

  switch (unavailable_info->reason) {
    case optimization_guide::mojom::ModelUnavailableReason::kUnknown:
      return blink::mojom::ModelAvailabilityCheckResult::kUnavailableUnknown;
    case optimization_guide::mojom::ModelUnavailableReason::kPendingAssets:
      return blink::mojom::ModelAvailabilityCheckResult::kDownloading;
    case optimization_guide::mojom::ModelUnavailableReason::kPendingUsage:
      return blink::mojom::ModelAvailabilityCheckResult::kDownloadable;
    case optimization_guide::mojom::ModelUnavailableReason::kNotSupported:
    case optimization_guide::mojom::ModelUnavailableReason::kTransientError:
      return ConvertModelNotSupportedReasonToModelAvailabilityCheckResult(
          unavailable_info->detailed_reason);
  }

  NOTREACHED();
}

// Checks if capabilities contain image or audio input (multimodal
// capabilities).
bool HasMultimodalInputCapabilities(
    const on_device_model::Capabilities& capabilities) {
  return capabilities.Has(on_device_model::CapabilityFlags::kImageInput) ||
         capabilities.Has(on_device_model::CapabilityFlags::kAudioInput);
}

// Checks if the expected outputs contain any invalid types.
// Models can generate text, thoughts and tool calls, but not images, audio, or
// tool responses.
bool HasInvalidOutputTypes(
    base::optional_ref<
        const std::vector<blink::mojom::AILanguageModelExpectedPtr>>
        expected_outputs) {
  if (!expected_outputs.has_value()) {
    return false;
  }
  for (const auto& expected_entry : expected_outputs.value()) {
    switch (expected_entry->type) {
      case blink::mojom::AILanguageModelPromptType::kText:
      case blink::mojom::AILanguageModelPromptType::kToolCall:
      case blink::mojom::AILanguageModelPromptType::kThought:
        // Valid output types.
        break;
      case blink::mojom::AILanguageModelPromptType::kImage:
      case blink::mojom::AILanguageModelPromptType::kAudio:
      case blink::mojom::AILanguageModelPromptType::kToolResponse:
        // Invalid output types - models don't generate these.
        return true;
    }
  }
  return false;
}

// Returns whether `expected` includes `type`.
bool HasExpectedType(
    base::optional_ref<
        const std::vector<blink::mojom::AILanguageModelExpectedPtr>> expected,
    blink::mojom::AILanguageModelPromptType type) {
  return expected.has_value() &&
         std::ranges::any_of(expected.value(), [type](const auto& entry) {
           return entry->type == type;
         });
}

// Returns whether `expected` includes thoughts.
bool HasThoughtType(
    base::optional_ref<
        const std::vector<blink::mojom::AILanguageModelExpectedPtr>> expected) {
  return HasExpectedType(expected,
                         blink::mojom::AILanguageModelPromptType::kThought);
}

// Returns whether `expected` includes tool calls.
bool HasToolCallType(
    base::optional_ref<
        const std::vector<blink::mojom::AILanguageModelExpectedPtr>> expected) {
  return HasExpectedType(expected,
                         blink::mojom::AILanguageModelPromptType::kToolCall);
}

// Returns whether `options` use Thinking Mode, by setting a thinking effort
// other than none or by expecting thought inputs or outputs.
bool UsesThinkingMode(
    const blink::mojom::AILanguageModelCreateOptions& options) {
  const bool sets_effort =
      options.thinking_effort.has_value() &&
      *options.thinking_effort !=
          blink::mojom::AILanguageModelThinkingEffort::kNone;
  return sets_effort || HasThoughtType(options.expected_inputs) ||
         HasThoughtType(options.expected_outputs);
}

// Returns whether streaming thought outputs to the page is enabled. Gated
// behind `enable_thought_outputs` separately from hidden thinking effort.
bool IsThoughtOutputsEnabled() {
  // Keep `const` (not `constexpr`): `kAIPromptAPIThinkingMode` is `dllimport`
  // on Windows component builds, so its address is not a constant expression.
  const base::FeatureParam<bool> kEnableThoughtOutputs{
      &blink::features::kAIPromptAPIThinkingMode, "enable_thought_outputs",
      false};
  return base::FeatureList::IsEnabled(
             blink::features::kAIPromptAPIThinkingMode) &&
         kEnableThoughtOutputs.Get();
}

on_device_model::Capabilities GetExpectedInputCapabilities(
    base::optional_ref<
        const std::vector<blink::mojom::AILanguageModelExpectedPtr>>
        expected_inputs) {
  on_device_model::Capabilities capabilities;
  if (expected_inputs.has_value()) {
    for (const auto& expected_entry : expected_inputs.value()) {
      switch (expected_entry->type) {
        case blink::mojom::AILanguageModelPromptType::kText:
        case blink::mojom::AILanguageModelPromptType::kThought:
          // Text and thought capabilities are included by default.
          break;
        case blink::mojom::AILanguageModelPromptType::kImage:
          capabilities.Put(on_device_model::CapabilityFlags::kImageInput);
          break;
        case blink::mojom::AILanguageModelPromptType::kAudio:
          capabilities.Put(on_device_model::CapabilityFlags::kAudioInput);
          break;
        case blink::mojom::AILanguageModelPromptType::kToolCall:
        case blink::mojom::AILanguageModelPromptType::kToolResponse:
          // Tool use capability is signaled by the presence of tool
          // declarations, not by expected input/output types.
          break;
      }
    }
  }
  return capabilities;
}

on_device_model::mojom::Priority GetPriorityFromVisibility(
    content::RenderFrameHost* rfh) {
  if (!rfh) {
    // If there is no rfh, this is a service worker. Treat as foreground always.
    return on_device_model::mojom::Priority::kForeground;
  }
  return rfh->GetVisibilityState() == content::PageVisibilityState::kVisible
             ? on_device_model::mojom::Priority::kForeground
             : on_device_model::mojom::Priority::kBackground;
}

// A struct for hashing and comparison of language base codes.
struct BaseCode {
  size_t operator()(const AILanguageCodePtr& l) const {
    return absl::DefaultHashContainerHash<std::string_view>()(
        language::ExtractBaseLanguage(l->code));
  }
  bool operator()(const AILanguageCodePtr& a,
                  const AILanguageCodePtr& b) const {
    return language::ExtractBaseLanguage(a->code) ==
           language::ExtractBaseLanguage(b->code);
  }
};
using LanguageSet = absl::flat_hash_set<AILanguageCodePtr, BaseCode, BaseCode>;

void Insert(LanguageSet& set, const AILanguageCodePtr& language) {
  if (language && !language->code.empty()) {
    set.insert(language.Clone());
  }
}

void Insert(LanguageSet& set, const std::vector<AILanguageCodePtr>& languages) {
  for (const AILanguageCodePtr& language : languages) {
    Insert(set, language);
  }
}

// Returns the use case name based on the `model_version` param from the
// `experimental_use_cases` field of the config.
template <typename FeatureConfigProto>
std::optional<std::string> GetExperimentalUseCaseByModelVersion(
    const FeatureConfigProto& feature_config) {
  if (base::FeatureList::IsEnabled(
          on_device_model::features::kAIApiFoundationalModel)) {
    std::string model_version = base::GetFieldTrialParamValueByFeature(
        on_device_model::features::kAIApiFoundationalModel, kModelVersionParam);
    auto it = feature_config.experimental_use_cases().find(model_version);
    if (it != feature_config.experimental_use_cases().end()) {
      return it->second;
    }
  }
  return std::nullopt;
}

template <typename FeatureConfigProto>
std::optional<FeatureConfigProto> ParseFeatureConfig(
    const std::optional<mojo_base::ProtoWrapper>& wrapper) {
  if (!wrapper.has_value()) {
    return std::nullopt;
  }
  auto any_config = wrapper->As<optimization_guide::proto::Any>();
  if (!any_config.has_value()) {
    return std::nullopt;
  }

  FeatureConfigProto feature_config;
  if (!feature_config.ParseFromString(any_config->value())) {
    return std::nullopt;
  }

  return feature_config;
}

template <typename FeatureConfigProto>
std::optional<std::string> GetUseCaseFromFeatureConfig(
    const std::optional<mojo_base::ProtoWrapper>& wrapper) {
  auto feature_config = ParseFeatureConfig<FeatureConfigProto>(wrapper);
  if (!feature_config) {
    return std::nullopt;
  }

  if (std::optional<std::string> experimental_use_case =
          GetExperimentalUseCaseByModelVersion(*feature_config)) {
    return experimental_use_case;
  }

  return feature_config->default_use_case();
}

// Creates a session for a feature by determining the correct model use case
// (e.g. default, performance preference, or experimental use case) via the
// provided `UseCaseResolver` and the feature configuration.
void CreateSessionWithConfigAndResolver(
    optimization_guide::ModelBrokerClient* broker_client,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor,
    base::OnceCallback<
        void(std::unique_ptr<optimization_guide::OnDeviceSession>)> callback,
    AIManager::UseCaseResolver resolver,
    optimization_guide::SessionConfigParams config_params,
    std::optional<mojo_base::ProtoWrapper> wrapper) {
  std::optional<std::string> use_case = std::move(resolver).Run(wrapper);

  if (!use_case.has_value() || use_case->empty()) {
    std::move(callback).Run(nullptr);
    return;
  }

  if (monitor) {
    broker_client->AddModelDownloadProgressObserver(*use_case,
                                                    std::move(monitor));
  }

  broker_client->CreateSession(*use_case, std::move(config_params),
                               std::move(callback));
}

// Convenience template that creates a session using the default use case
// resolution logic derived from `FeatureConfigProto`.
template <typename FeatureConfigProto>
void CreateSessionWithConfig(
    optimization_guide::ModelBrokerClient* broker_client,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor,
    base::OnceCallback<
        void(std::unique_ptr<optimization_guide::OnDeviceSession>)> callback,
    std::optional<mojo_base::ProtoWrapper> wrapper) {
  CreateSessionWithConfigAndResolver(
      broker_client, std::move(monitor), std::move(callback),
      base::BindOnce(&GetUseCaseFromFeatureConfig<FeatureConfigProto>),
      ::optimization_guide::SessionConfigParams{}, std::move(wrapper));
}

void RequestAssetsAndWaitForClient(
    optimization_guide::ModelBrokerClient* broker_client,
    const std::string& use_case,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor,
    base::OnceCallback<void(base::WeakPtr<optimization_guide::ModelClient>)>
        callback) {
  if (monitor) {
    broker_client->AddModelDownloadProgressObserver(use_case,
                                                    std::move(monitor));
  }

  broker_client->RequestAssetsFor(use_case);
  broker_client->GetSubscriber(use_case).WaitForClient(std::move(callback));
}

// Request assets and wait for the model broker client to become
// available by reading the use case from the use case config provided by the
// model broker.
template <typename FeatureConfigProto>
void RequestAssetsAndWaitForClientWithConfig(
    optimization_guide::ModelBrokerClient* broker_client,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor,
    base::OnceCallback<void(base::WeakPtr<optimization_guide::ModelClient>)>
        callback,
    std::optional<mojo_base::ProtoWrapper> wrapper) {
  std::optional<std::string> use_case =
      GetUseCaseFromFeatureConfig<FeatureConfigProto>(wrapper);

  if (!use_case.has_value() || use_case->empty()) {
    std::move(callback).Run(nullptr);
    return;
  }

  RequestAssetsAndWaitForClient(broker_client, *use_case, std::move(monitor),
                                std::move(callback));
}

template <typename OptionsPtr>
LanguageSet GetLanguages(const OptionsPtr& options) {
  LanguageSet languages;
  if (options) {
    Insert(languages, options->expected_input_languages);
    Insert(languages, options->expected_context_languages);
    Insert(languages, options->output_language);
  }
  return languages;
}

template <>
LanguageSet GetLanguages(
    const blink::mojom::AIProofreaderCreateOptionsPtr& options) {
  LanguageSet languages;
  if (options) {
    Insert(languages, options->expected_input_languages);
    Insert(languages, options->correction_explanation_language);
  }
  return languages;
}

template <>
LanguageSet GetLanguages(
    const blink::mojom::AILanguageModelCreateOptionsPtr& options) {
  LanguageSet languages;
  if (options && options->expected_inputs.has_value()) {
    for (const auto& expected_entry : options->expected_inputs.value()) {
      if (expected_entry->languages.has_value()) {
        for (const auto& language : expected_entry->languages.value()) {
          Insert(languages, language);
        }
      }
    }
  }
  if (options && options->expected_outputs.has_value()) {
    for (const auto& expected_entry : options->expected_outputs.value()) {
      if (expected_entry->languages.has_value()) {
        for (const auto& language : expected_entry->languages.value()) {
          Insert(languages, language);
        }
      }
    }
  }
  return languages;
}

template <typename Range>
bool AreLanguagesEnabled(
    const Range& requested,
    const std::optional<base::flat_set<std::string>>& enabled) {
  // If `enabled` is nullopt, then all languages are considered available.
  if (!enabled) {
    return true;
  }
  return std::ranges::all_of(requested, [&](const auto& lang) {
    return enabled->contains(language::ExtractBaseLanguage(lang->code));
  });
}

#if !BUILDFLAG(IS_ANDROID)
template <>
LanguageSet GetLanguages(
    const blink::mojom::AIDecisionModelCreateOptionsPtr& options) {
  LanguageSet languages;
  if (options && options->expected_input_languages.has_value()) {
    Insert(languages, options->expected_input_languages.value());
  }
  return languages;
}
#endif

// Returns whether an output language was specified or initialized here using an
// inferred language, i.e. when all input languages use the same base language.
template <typename OptionsWithOutputLanguagePtrType>
bool CheckAndFixOutputLanguage(OptionsWithOutputLanguagePtrType& options,
                               const LanguageSet& languages) {
  if ((!options->output_language || options->output_language->code.empty()) &&
      languages.size() == 1) {
    options->output_language = languages.begin()->Clone();
  }
  return options->output_language && !options->output_language->code.empty();
}

template <>
bool CheckAndFixOutputLanguage(
    blink::mojom::AIProofreaderCreateOptionsPtr& options,
    const LanguageSet& languages) {
  if ((!options->correction_explanation_language ||
       options->correction_explanation_language->code.empty()) &&
      languages.size() == 1) {
    options->correction_explanation_language = languages.begin()->Clone();
  }
  return options->correction_explanation_language &&
         !options->correction_explanation_language->code.empty();
}

// Returns whether an output language was specified; does not initialize.
template <>
bool CheckAndFixOutputLanguage(
    blink::mojom::AILanguageModelCreateOptionsPtr& options,
    const LanguageSet& languages) {
  if (options->expected_outputs.has_value()) {
    for (const auto& expected_entry : options->expected_outputs.value()) {
      if (expected_entry->languages.has_value()) {
        if (std::ranges::any_of(expected_entry->languages.value(),
                                [](const AILanguageCodePtr& lang) {
                                  return !lang->code.empty();
                                })) {
          return true;
        }
      }
    }
  }
  return false;
}

#if !BUILDFLAG(IS_ANDROID)
// The Decisions API has no output language.
template <>
bool CheckAndFixOutputLanguage(
    blink::mojom::AIDecisionModelCreateOptionsPtr& options,
    const LanguageSet& languages) {
  return true;
}
#endif

bool IsLanguageInSet(const blink::mojom::AILanguageCodePtr& language,
                     const base::flat_set<std::string>& set) {
  return language &&
         set.contains(language::ExtractBaseLanguage(language->code));
}

// Checks if the provided options satisfy the requirements for the 'speed'
// performance preference:
// 1. Languages must be supported for speed preference.
// 2. Type must not be Teaser.
// 3. `shared_context` must not be specified.
// TODO(crbug.com/508631503): In the long term, model configs should express
// the subset of supported options, and this matching code should be more
// generalized.
enum class SpeedPreferenceIncompatibilityReason {
  kOutputLanguageNotSupported,
  kInputLanguageNotSupported,
  kContextLanguageNotSupported,
  kSharedContextNotSupported,
  kTypeNotSupported,
  kManifestBrokerDisabled,
};

base::expected<void, SpeedPreferenceIncompatibilityReason>
IsSpeedPreferenceCompatible(
    const blink::mojom::AISummarizerCreateOptionsPtr& options) {
  if (!base::FeatureList::IsEnabled(
          optimization_guide::kOptimizationGuideManifestBroker)) {
    return base::unexpected(
        SpeedPreferenceIncompatibilityReason::kManifestBrokerDisabled);
  }

  auto supported_langs =
      AISummarizer::GetSupportedLanguagesForSpeedPreference();

  if (options->output_language &&
      !IsLanguageInSet(options->output_language, supported_langs)) {
    return base::unexpected(
        SpeedPreferenceIncompatibilityReason::kOutputLanguageNotSupported);
  }
  if (!AreLanguagesEnabled(options->expected_input_languages,
                           supported_langs)) {
    return base::unexpected(
        SpeedPreferenceIncompatibilityReason::kInputLanguageNotSupported);
  }
  if (!AreLanguagesEnabled(options->expected_context_languages,
                           supported_langs)) {
    return base::unexpected(
        SpeedPreferenceIncompatibilityReason::kContextLanguageNotSupported);
  }
  if (options->shared_context.has_value() &&
      !options->shared_context.value().empty()) {
    return base::unexpected(
        SpeedPreferenceIncompatibilityReason::kSharedContextNotSupported);
  }

  if (options->type == blink::mojom::AISummarizerType::kTeaser) {
    return base::unexpected(
        SpeedPreferenceIncompatibilityReason::kTypeNotSupported);
  }

  return base::ok();
}

std::optional<std::string> ResolveSummarizerUseCaseName(
    const blink::mojom::AISummarizerCreateOptionsPtr& options,
    const std::optional<mojo_base::ProtoWrapper>& config_wrapper) {
  // Keys used in the preference_use_cases map in the manifest.
  constexpr char kPreferenceSpeed[] = "speed";

  auto metadata =
      ParseFeatureConfig<optimization_guide::proto::SummarizerFeatureConfig>(
          config_wrapper);
  if (!metadata) {
    return std::nullopt;
  }

  std::optional<std::string> use_case =
      GetExperimentalUseCaseByModelVersion(*metadata).value_or(
          metadata->default_use_case());
  if (!options) {
    return use_case;
  }

  const char* pref_str = nullptr;
  switch (options->preference) {
    case blink::mojom::PerformancePreference::kAuto:
    case blink::mojom::PerformancePreference::kCapability:
      return use_case;
    case blink::mojom::PerformancePreference::kSpeed:
      pref_str = kPreferenceSpeed;
      break;
  }

  auto it = metadata->preference_use_cases().find(pref_str);
  if (it != metadata->preference_use_cases().end()) {
    return it->second;
  }
  VLOG(1) << "Manifest missing preference use case mapping for: " << pref_str;
  return std::nullopt;
}

void CheckAndLogEligibility(
    content::BrowserContext* browser_context,
    optimization_guide::mojom::OnDeviceFeature feature) {
  auto* service = OptimizationGuideKeyedServiceFactory::GetForProfile(
      Profile::FromBrowserContext(browser_context));
  if (service) {
    base::UmaHistogramEnumeration(
        base::StrCat(
            {"OptimizationGuide.ModelExecution.OnDeviceModelEligibilityReason.",
             optimization_guide::GetVariantName(feature)}),
        service->GetOnDeviceModelEligibility(feature));
  }
}

template <typename OptionsPtr>
uint32_t GetInputContextLimit(
    const OptionsPtr& options,
    const optimization_guide::OnDeviceSession* session = nullptr) {
  if (session && session->GetTokenLimits().max_execute_tokens > 0) {
    return session->GetTokenLimits().max_execute_tokens;
  }
  if constexpr (std::is_same_v<OptionsPtr,
                               blink::mojom::AISummarizerCreateOptionsPtr>) {
    return AISummarizer::GetInputContextLimit(options);
  }
  if constexpr (std::is_same_v<OptionsPtr,
                               blink::mojom::AIProofreaderCreateOptionsPtr>) {
    return AIProofreader::GetInputContextLimit(options);
  }
  return blink::mojom::kWritingAssistanceMaxInputTokenSize;
}

std::string_view AILanguageModelSamplingModeToString(
    blink::mojom::AILanguageModelSamplingMode sampling_mode) {
  switch (sampling_mode) {
    case blink::mojom::AILanguageModelSamplingMode::kMostPredictable:
      return "most-predictable";
    case blink::mojom::AILanguageModelSamplingMode::kPredictable:
      return "predictable";
    case blink::mojom::AILanguageModelSamplingMode::kSlightlyPredictable:
      return "slightly-predictable";
    case blink::mojom::AILanguageModelSamplingMode::kBalanced:
      return "balanced";
    case blink::mojom::AILanguageModelSamplingMode::kSlightlyCreative:
      return "slightly-creative";
    case blink::mojom::AILanguageModelSamplingMode::kCreative:
      return "creative";
    case blink::mojom::AILanguageModelSamplingMode::kMostCreative:
      return "most-creative";
  }
  NOTREACHED();
}

#if !BUILDFLAG(IS_ANDROID)
std::string GetLayaUseCase(AIManager::DecisionModelBackend backend) {
  using Backend = AIManager::DecisionModelBackend;
  switch (backend) {
    case Backend::kLayaEnWint8:
      return "laya_en_wint8";
    case Backend::kLayaMlWint8:
      return "laya_ml_wint8";
    case Backend::kEmbeddingGemmaV1:
    case Backend::kLanguageModel:
      NOTREACHED();
  }
}

std::optional<size_t> FindExceedingLayaOptionCount(
    const DecisionModelSchemaCompiler::CompiledSchema& schema) {
  for (const auto& question : schema.questions) {
    if (question.options.size() > AILayaDecisionModel::kMaxOptions) {
      return question.options.size();
    }
  }
  return std::nullopt;
}

// Only the manifest broker resolves the Prompt API's model from its feature
// config. Also requires the CPU backend as a temporary workaround for GPU
// backend scoring issues: on GPU, scoring options back to back on session
// clones can return wrong scores or crash the model service. Since `AIManager`
// cannot inspect which backend a model uses, requiring
// `kOnDeviceModelForceCpuBackend` also makes the API unavailable on devices
// that would already run the model on CPU by default.
// TODO(crbug.com/571218294): Stop requiring `kOnDeviceModelForceCpuBackend`
// once scoring works on GPU, or check the loaded model's backend once it is
// exposed.
bool AreLanguageModelDecisionModelFeaturesEnabled() {
  return base::FeatureList::IsEnabled(
             optimization_guide::kOptimizationGuideManifestBroker) &&
         base::FeatureList::IsEnabled(
             on_device_model::features::kOnDeviceModelForceCpuBackend);
}

// Returns backends enabled by `backend` (`"*"` or `,`-separated names; use
// `%2C` on `--enable-features`); the first enabled backend is the default.
std::vector<AIManager::DecisionModelBackend> GetEnabledDecisionModelBackends() {
  using Backend = AIManager::DecisionModelBackend;
  static constexpr std::pair<std::string_view, Backend> kBackends[] = {
      {"embedding_gemma_v1", Backend::kEmbeddingGemmaV1},
      {"language_model", Backend::kLanguageModel},
      {"laya_en_wint8", Backend::kLayaEnWint8},
      {"laya_ml_wint8", Backend::kLayaMlWint8},
  };
  const base::FeatureParam<std::string> kBackend{
      &blink::features::kAIDecisionModelAPI, "backend", "*"};
  std::vector<Backend> enabled;
  for (const std::string& token :
       base::SplitString(kBackend.Get(), ",", base::TRIM_WHITESPACE,
                         base::SPLIT_WANT_NONEMPTY)) {
    for (const auto& [name, backend] : kBackends) {
      if ((token == "*" || token == name) &&
          (backend != Backend::kLanguageModel ||
           AreLanguageModelDecisionModelFeaturesEnabled()) &&
          !std::ranges::contains(enabled, backend)) {
        enabled.push_back(backend);
      }
    }
  }
  return enabled;
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Returns the default and max sampling params for the LanguageModel API.
blink::mojom::AILanguageModelParamsPtr GetLanguageModelParamsFromClient(
    base::WeakPtr<optimization_guide::ModelClient> model_client) {
  if (!model_client) {
    return nullptr;
  }
  auto sampling_params_config = model_client->GetSamplingParamsConfig();
  if (!sampling_params_config.has_value()) {
    return nullptr;
  }

  auto model_info = blink::mojom::AILanguageModelParams::New(
      blink::mojom::AILanguageModelSamplingParams::New(),
      blink::mojom::AILanguageModelSamplingParams::New());

  model_info->default_sampling_params->top_k =
      sampling_params_config->default_top_k;
  model_info->default_sampling_params->temperature =
      sampling_params_config->default_temperature;

  model_info->max_sampling_params->top_k =
      on_device_model::features::GetOnDeviceModelMaxTopK();
  model_info->max_sampling_params->temperature = kDefaultMaxTemperature;

  auto metadata = model_client->GetFeatureMetadata();
  if (metadata.has_value()) {
    auto parsed_metadata = AILanguageModel::ParseMetadata(metadata.value());
    if (parsed_metadata.has_max_sampling_params()) {
      auto max_sampling_params = parsed_metadata.max_sampling_params();
      if (max_sampling_params.has_top_k()) {
        model_info->max_sampling_params->top_k = max_sampling_params.top_k();
      }
      if (max_sampling_params.has_temperature()) {
        model_info->max_sampling_params->temperature =
            max_sampling_params.temperature();
      }
    }
  }

  return model_info;
}

}  // namespace

AIManager::AIManager(content::BrowserContext* browser_context,
                     content::RenderFrameHost* rfh)
    : context_bound_object_set_(GetPriorityFromVisibility(rfh)),
      browser_context_(browser_context),
      rfh_(rfh ? rfh->GetWeakDocumentPtr() : content::WeakDocumentPtr()) {
  if (rfh && rfh->GetRenderWidgetHost()) {
    widget_observer_.Observe(rfh->GetRenderWidgetHost());
  }
  auto* service = OptimizationGuideKeyedServiceFactory::GetForProfile(
      Profile::FromBrowserContext(browser_context_));
  if (service) {
    model_broker_client_ = service->CreateModelBrokerClient();
    profile_has_optimization_guide_keyed_service_ = true;
  }
}

AIManager::~AIManager() = default;

void AIManager::AddReceiver(
    mojo::PendingReceiver<blink::mojom::AIManager> receiver) {
  receivers_.Add(this, std::move(receiver));
}

bool AIManager::IsPromptApiEnabled() const {
  if (base::FeatureList::IsEnabled(blink::features::kAIPromptAPI)) {
    return true;
  }
  if (base::FeatureList::IsEnabled(
          blink::features::kAIPromptAPIMultimodalInput)) {
    return true;
  }
  return false;
}

void AIManager::CanCreateLanguageModel(
    blink::mojom::AILanguageModelCreateOptionsPtr options,
    CanCreateLanguageModelCallback callback) {
  if (!IsPromptApiEnabled()) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableFeatureNotEnabled);
    return;
  }
  if (IsPermissionsPolicyBlocked(
          network::mojom::PermissionsPolicyFeature::kLanguageModel)) {
    receivers_.ReportBadMessage("Permissions policy disabled");
    return;
  }
  if (auto pref_blocked_result = GetPrefBlockedResult()) {
    std::move(callback).Run(*pref_blocked_result);
    return;
  }

  on_device_model::Capabilities input_capabilities;
  if (options) {
    input_capabilities = GetExpectedInputCapabilities(options->expected_inputs);
    // Check if outputs request invalid types (image/audio/tool response).
    // Models can generate text, thoughts and tool calls, but not multimodal
    // content or tool responses.
    if (HasInvalidOutputTypes(options->expected_outputs)) {
      std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                  kUnavailableModelAdaptationNotAvailable);
      return;
    }
    // Check if multimodal input (image/audio) is used without the feature flag.
    if (HasMultimodalInputCapabilities(input_capabilities) &&
        !base::FeatureList::IsEnabled(
            blink::features::kAIPromptAPIMultimodalInput)) {
      std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                  kUnavailableModelAdaptationNotAvailable);
      return;
    }
    // Tool use capability is signaled by the presence of tool declarations.
    if (options->tools.has_value() && !options->tools->empty()) {
      // Check if tool declarations are used without the feature flag or fail
      // validation.
      if (!base::FeatureList::IsEnabled(blink::features::kAIPromptAPIToolUse) ||
          AILanguageModel::GetInvalidToolsError(*options->tools).has_value()) {
        std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                    kUnavailableModelAdaptationNotAvailable);
        return;
      }
      input_capabilities.Put(on_device_model::CapabilityFlags::kToolUse);
    }
    // Check if tool call outputs are used without the feature flag.
    if (HasToolCallType(options->expected_outputs) &&
        !base::FeatureList::IsEnabled(blink::features::kAIPromptAPIToolUse)) {
      std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                  kUnavailableModelAdaptationNotAvailable);
      return;
    }
    // Check if Thinking Mode or thought outputs are used without their flags.
    if ((UsesThinkingMode(*options) &&
         !base::FeatureList::IsEnabled(
             blink::features::kAIPromptAPIThinkingMode)) ||
        (HasThoughtType(options->expected_outputs) &&
         !IsThoughtOutputsEnabled())) {
      std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                  kUnavailableModelAdaptationNotAvailable);
      return;
    }
  }

  if (!CheckAndFixLanguages(
          options, "LanguageModel",
          AILanguageModel::GetEnabledLanguageBaseCodes(),
          AILanguageModel::GetDefaultSupportedLanguageBaseCodes())) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableUnsupportedLanguage);
    return;
  }

  if (base::FeatureList::IsEnabled(
          optimization_guide::kOptimizationGuideManifestBroker)) {
    CanCreateSessionWithConfig<
        optimization_guide::proto::PromptApiFeatureConfig>(
        optimization_guide::mojom::OnDeviceFeature::kPromptApi,
        input_capabilities, std::move(callback));
  } else {
    CanCreateSession(optimization_guide::mojom::OnDeviceFeature::kPromptApi,
                     input_capabilities, std::move(callback));
  }
}

void AIManager::CreateLanguageModel(
    mojo::PendingRemote<blink::mojom::AIManagerCreateLanguageModelClient>
        client,
    blink::mojom::AILanguageModelCreateOptionsPtr options,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor) {
  CHECK(options);
  if (!IsPromptApiEnabled()) {
    receivers_.ReportBadMessage("Feature not enabled");
    return;
  }
  if (IsBlocked(network::mojom::PermissionsPolicyFeature::kLanguageModel)) {
    receivers_.ReportBadMessage("Policy or user setting disabled");
    return;
  }
  if (!CheckAndFixLanguages(
          options, "LanguageModel",
          AILanguageModel::GetEnabledLanguageBaseCodes(),
          AILanguageModel::GetDefaultSupportedLanguageBaseCodes())) {
    receivers_.ReportBadMessage("Unsupported language options");
    return;
  }
  if (auto error =
          AILanguageModel::GetInvalidToolRoleError(options->initial_prompts)) {
    receivers_.ReportBadMessage(*error);
    return;
  }
  if (options->tools.has_value()) {
    if (auto error = AILanguageModel::GetInvalidToolsError(*options->tools)) {
      receivers_.ReportBadMessage(*error);
      return;
    }
  }

  CheckAndLogEligibility(
      browser_context_, optimization_guide::mojom::OnDeviceFeature::kPromptApi);

  if (!model_broker_client_) {
    mojo::Remote<blink::mojom::AIManagerCreateLanguageModelClient>
        client_remote(std::move(client));
    on_device_ai::SendClientRemoteError(
        client_remote,
        blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
    return;
  }

  if (base::FeatureList::IsEnabled(
          optimization_guide::kOptimizationGuideManifestBroker)) {
    model_broker_client_->GetConfig(
        optimization_guide::mojom::OnDeviceFeature::kPromptApi,
        base::BindOnce(&RequestAssetsAndWaitForClientWithConfig<
                           optimization_guide::proto::PromptApiFeatureConfig>,
                       model_broker_client_.get(), std::move(monitor),
                       base::BindOnce(&AIManager::CreateLanguageModelInternal,
                                      weak_factory_.GetWeakPtr(),
                                      std::move(client), std::move(options))));
  } else {
    RequestAssetsAndWaitForClient(
        model_broker_client_.get(),
        optimization_guide::ToUseCaseName(
            optimization_guide::mojom::OnDeviceFeature::kPromptApi),
        std::move(monitor),
        base::BindOnce(&AIManager::CreateLanguageModelInternal,
                       weak_factory_.GetWeakPtr(), std::move(client),
                       std::move(options)));
  }
}

void AIManager::CreateLanguageModelInternal(
    mojo::PendingRemote<blink::mojom::AIManagerCreateLanguageModelClient>
        client,
    blink::mojom::AILanguageModelCreateOptionsPtr options,
    base::WeakPtr<optimization_guide::ModelClient> model_client) {
  if (!model_client) {
    mojo::Remote<blink::mojom::AIManagerCreateLanguageModelClient>
        client_remote(std::move(client));
    on_device_ai::SendClientRemoteError(
        client_remote,
        blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
    return;
  }

  blink::mojom::AILanguageModelParamsPtr language_model_params =
      GetLanguageModelParamsFromClient(model_client);
  blink::mojom::AILanguageModelSamplingParamsPtr sampling_params =
      std::move(options->sampling_params);
  auto params = on_device_model::mojom::SessionParams::New();

  // Get sampling mode params values from model metadata, or use fallbacks.
  if (options->sampling_mode.has_value()) {
    switch (options->sampling_mode.value()) {
      case blink::mojom::AILanguageModelSamplingMode::kMostPredictable:
        params->temperature = kMostPredictableTemperature;
        params->top_k = kMostPredictableTopK;
        break;
      case blink::mojom::AILanguageModelSamplingMode::kPredictable:
        params->temperature = kPredictableTemperature;
        params->top_k = kPredictableTopK;
        break;
      case blink::mojom::AILanguageModelSamplingMode::kSlightlyPredictable:
        params->temperature = kSlightlyPredictableTemperature;
        params->top_k = kSlightlyPredictableTopK;
        break;
      case blink::mojom::AILanguageModelSamplingMode::kBalanced:
        params->temperature = kBalancedTemperature;
        params->top_k = kBalancedTopK;
        break;
      case blink::mojom::AILanguageModelSamplingMode::kSlightlyCreative:
        params->temperature = kSlightlyCreativeTemperature;
        params->top_k = kSlightlyCreativeTopK;
        break;
      case blink::mojom::AILanguageModelSamplingMode::kCreative:
        params->temperature = kCreativeTemperature;
        params->top_k = kCreativeTopK;
        break;
      case blink::mojom::AILanguageModelSamplingMode::kMostCreative:
        params->temperature = kMostCreativeTemperature;
        params->top_k = kMostCreativeTopK;
        break;
    }

    std::string_view mode_str =
        AILanguageModelSamplingModeToString(options->sampling_mode.value());
    auto metadata = model_client->GetFeatureMetadata();
    if (!metadata.has_value()) {
      VLOG(1)
          << "Manifest metadata missing when resolving sampling preset for: "
          << mode_str;
    } else {
      auto parsed_metadata = AILanguageModel::ParseMetadata(metadata.value());
      bool preset_found = false;
      for (const auto& preset : parsed_metadata.sampling_presets()) {
        if (preset.name() == mode_str) {
          preset_found = true;
          if (preset.has_temperature()) {
            params->temperature = preset.temperature();
          } else {
            VLOG(1) << "Sampling preset '" << mode_str
                    << "' missing temperature in manifest metadata.";
          }
          if (preset.has_top_k()) {
            params->top_k = preset.top_k();
          } else {
            VLOG(1) << "Sampling preset '" << mode_str
                    << "' missing top_k in manifest metadata.";
          }
          break;
        }
      }
      if (!preset_found) {
        VLOG(1) << "Manifest metadata missing sampling preset for: "
                << mode_str;
      }
    }
  } else if (sampling_params) {
    params->temperature = sampling_params->temperature;
    params->top_k = sampling_params->top_k;
  } else {
    params->temperature =
        language_model_params->default_sampling_params->temperature;
    params->top_k = language_model_params->default_sampling_params->top_k;
  }

  // Clamp the values against the model's actual capabilities
  params->top_k = std::min(std::max(kMinTopK, params->top_k),
                           language_model_params->max_sampling_params->top_k);
  params->temperature =
      std::min(std::max(kMinTemperature, params->temperature),
               language_model_params->max_sampling_params->temperature);

  auto* service = OptimizationGuideKeyedServiceFactory::GetForProfile(
      Profile::FromBrowserContext(browser_context_));
  params->capabilities = GetExpectedInputCapabilities(options->expected_inputs);
  // Tool use capability is signaled by the presence of tool declarations.
  if (options->tools.has_value() && !options->tools->empty()) {
    params->capabilities.Put(on_device_model::CapabilityFlags::kToolUse);
  }
  // Check if outputs request invalid types (image/audio/tool response).
  // Models can generate text, thoughts and tool calls, but not multimodal
  // content or tool responses.
  if (HasInvalidOutputTypes(options->expected_outputs)) {
    receivers_.ReportBadMessage("Invalid output types");
    return;
  }
  // Check if Thinking Mode, thought outputs, or tool call outputs are used
  // without their flags.
  if ((UsesThinkingMode(*options) &&
       !base::FeatureList::IsEnabled(
           blink::features::kAIPromptAPIThinkingMode)) ||
      (HasThoughtType(options->expected_outputs) &&
       !IsThoughtOutputsEnabled()) ||
      (HasToolCallType(options->expected_outputs) &&
       !base::FeatureList::IsEnabled(blink::features::kAIPromptAPIToolUse))) {
    mojo::Remote<blink::mojom::AIManagerCreateLanguageModelClient>
        client_remote(std::move(client));
    on_device_ai::SendClientRemoteError(
        client_remote,
        blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
    return;
  }
  if (!params->capabilities.empty()) {
    // Check if image/audio/tool input types are used without feature flags, or
    // the model doesn't support the requested capabilities.
    if ((HasMultimodalInputCapabilities(params->capabilities) &&
         !base::FeatureList::IsEnabled(
             blink::features::kAIPromptAPIMultimodalInput)) ||
        (params->capabilities.Has(on_device_model::CapabilityFlags::kToolUse) &&
         !base::FeatureList::IsEnabled(blink::features::kAIPromptAPIToolUse)) ||
        !model_client->capabilities().HasAll(params->capabilities)) {
      mojo::Remote<blink::mojom::AIManagerCreateLanguageModelClient>
          client_remote(std::move(client));
      on_device_ai::SendClientRemoteError(
          client_remote,
          blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
      return;
    }
  }

  mojo::PendingRemote<on_device_model::mojom::Session> session;
  model_client->solution().CreateSession(
      session.InitWithNewPipeAndPassReceiver(), params.Clone());

  const auto base_model = model_client->base_model();
  auto model = std::make_unique<AILanguageModel>(
      context_bound_object_set_, std::move(params), std::move(model_client),
      std::move(session),
      service->GetOptimizationGuideLogger()
          ? service->GetOptimizationGuideLogger()->GetWeakPtr()
          : nullptr);
  std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
  if (options->tools.has_value()) {
    tools = std::move(options->tools.value());
  }
  model->Initialize(std::move(options->initial_prompts), std::move(tools),
                    options->thinking_effort.value_or(
                        blink::mojom::AILanguageModelThinkingEffort::kNone),
                    HasThoughtType(options->expected_outputs),
                    std::move(client));

  context_bound_object_set_.AddContextBoundObject(std::move(model));
  OnModelSessionCreated(base_model);
}

void AIManager::CanCreateSummarizer(
    blink::mojom::AISummarizerCreateOptionsPtr options,
    CanCreateSummarizerCallback callback) {
  if (!base::FeatureList::IsEnabled(blink::features::kAISummarizationAPI)) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableFeatureNotEnabled);
    return;
  }
  if (IsPermissionsPolicyBlocked(
          network::mojom::PermissionsPolicyFeature::kSummarizer)) {
    receivers_.ReportBadMessage("Permissions policy disabled");
    return;
  }
  if (auto pref_blocked_result = GetPrefBlockedResult()) {
    std::move(callback).Run(*pref_blocked_result);
    return;
  }
  if (!CheckAndFixLanguages(
          options, "Summarizer", AISummarizer::GetEnabledLanguageBaseCodes(),
          AISummarizer::GetDefaultSupportedLanguageBaseCodes())) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableUnsupportedLanguage);
    return;
  }

  if (options &&
      options->preference == blink::mojom::PerformancePreference::kSpeed) {
    if (!base::FeatureList::IsEnabled(
            blink::features::kAISummarizationPerformancePreference)) {
      receivers_.ReportBadMessage(
          "Speed preference requested but feature disabled");
      return;
    }
    auto result = IsSpeedPreferenceCompatible(options);
    if (!result.has_value()) {
      std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                  kUnavailableIncompatiblePreferenceOptions);
      return;
    }
    if (options->format == blink::mojom::AISummarizerFormat::kMarkDown) {
      MaybeLogSpeedPreferenceMarkdownWarning();
    }
  }

  if (base::FeatureList::IsEnabled(
          optimization_guide::kOptimizationGuideManifestBroker)) {
    CanCreateSessionWithConfig<
        optimization_guide::proto::SummarizerFeatureConfig>(
        optimization_guide::mojom::OnDeviceFeature::kSummarize,
        on_device_model::Capabilities(), std::move(callback),
        base::BindOnce(&ResolveSummarizerUseCaseName, std::move(options)));
  } else {
    CanCreateSession(optimization_guide::mojom::OnDeviceFeature::kSummarize,
                     on_device_model::Capabilities(), std::move(callback));
  }
}

void AIManager::CreateSummarizer(
    mojo::PendingRemote<blink::mojom::AIManagerCreateSummarizerClient> client,
    blink::mojom::AISummarizerCreateOptionsPtr options,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor) {
  if (!base::FeatureList::IsEnabled(blink::features::kAISummarizationAPI)) {
    receivers_.ReportBadMessage("Feature not enabled");
    return;
  }
  if (IsBlocked(network::mojom::PermissionsPolicyFeature::kSummarizer)) {
    receivers_.ReportBadMessage("Policy or user setting disabled");
    return;
  }
  if (!CheckAndFixLanguages(
          options, "Summarizer", AISummarizer::GetEnabledLanguageBaseCodes(),
          AISummarizer::GetDefaultSupportedLanguageBaseCodes())) {
    receivers_.ReportBadMessage("Unsupported language options");
    return;
  }

  if (options &&
      options->preference == blink::mojom::PerformancePreference::kSpeed) {
    if (!base::FeatureList::IsEnabled(
            blink::features::kAISummarizationPerformancePreference)) {
      receivers_.ReportBadMessage(
          "Speed preference requested but feature disabled");
      return;
    }
    auto result = IsSpeedPreferenceCompatible(options);
    if (!result.has_value()) {
      receivers_.ReportBadMessage("Incompatible speed preference options");
      return;
    }
    if (options->format == blink::mojom::AISummarizerFormat::kMarkDown) {
      MaybeLogSpeedPreferenceMarkdownWarning();
    }
  }

  CheckAndLogEligibility(
      browser_context_, optimization_guide::mojom::OnDeviceFeature::kSummarize);

  if (!model_broker_client_) {
    mojo::Remote<blink::mojom::AIManagerCreateSummarizerClient> client_remote(
        std::move(client));
    on_device_ai::SendClientRemoteError(
        client_remote,
        blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
    return;
  }

  if (options &&
      options->preference == blink::mojom::PerformancePreference::kSpeed) {
    auto* rfh = rfh_.AsRenderFrameHostIfValid();
    if (rfh) {
      rfh->AddMessageToConsole(
          blink::mojom::ConsoleMessageLevel::kWarning,
          "We're rapidly iterating on the training set for the smaller expert "
          "model used with the 'speed' preference, and welcome your feedback "
          "here: https://issues.chromium.org/issues/new?component=1617227");
    }
  }

  // Clone because `options` is move-only but needed by both
  // `CreateSummarizerSessionCallback` and the use case resolver.
  auto options_clone = options ? options.Clone() : nullptr;
  auto callback =
      CreateSummarizerSessionCallback(std::move(options), std::move(client));

  optimization_guide::SessionConfigParams config_params;
  if (base::FeatureList::IsEnabled(
          on_device_model::features::kOnDeviceModelSpeculativeDecoding) &&
      (!options_clone ||
       options_clone->preference ==
           blink::mojom::PerformancePreference::kAuto ||
       options_clone->preference ==
           blink::mojom::PerformancePreference::kCapability)) {
    config_params.sampling_params = optimization_guide::SamplingParams{
        .top_k = 1,
        .temperature = 0.0f,
    };
  }

  if (base::FeatureList::IsEnabled(
          optimization_guide::kOptimizationGuideManifestBroker)) {
    model_broker_client_->GetConfig(
        optimization_guide::mojom::OnDeviceFeature::kSummarize,
        base::BindOnce(&CreateSessionWithConfigAndResolver,
                       model_broker_client_.get(), std::move(monitor),
                       std::move(callback),
                       base::BindOnce(&ResolveSummarizerUseCaseName,
                                      std::move(options_clone)),
                       std::move(config_params)));
  } else {
    if (monitor) {
      model_broker_client_->AddModelDownloadProgressObserver(
          optimization_guide::ToUseCaseName(
              optimization_guide::mojom::OnDeviceFeature::kSummarize),
          std::move(monitor));
    }
    model_broker_client_->CreateSession(
        optimization_guide::mojom::OnDeviceFeature::kSummarize,
        std::move(config_params), std::move(callback));
  }
}

// Returns a callback to handle session creation for the summarizer.
base::OnceCallback<void(std::unique_ptr<optimization_guide::OnDeviceSession>)>
AIManager::CreateSummarizerSessionCallback(
    blink::mojom::AISummarizerCreateOptionsPtr options,
    mojo::PendingRemote<blink::mojom::AIManagerCreateSummarizerClient> client) {
  optimization_guide::MultimodalMessage initial_request =
      AISummarizer::ToInitialRequest(options);

  return base::BindOnce(&AIManager::OnSessionCreated<
                            AISummarizer, blink::mojom::AISummarizer,
                            blink::mojom::AIManagerCreateSummarizerClient,
                            blink::mojom::AISummarizerCreateOptionsPtr>,
                        weak_factory_.GetWeakPtr(), std::move(options),
                        std::move(initial_request), std::move(client));
}

void AIManager::CanCreateProofreader(
    blink::mojom::AIProofreaderCreateOptionsPtr options,
    CanCreateProofreaderCallback callback) {
  if (!base::FeatureList::IsEnabled(blink::features::kAIProofreadingAPI)) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableFeatureNotEnabled);
    return;
  }
  // TODO(crbug.com/466425250): Enforce permissions policy.
  // TODO(crbug.com/424673180): Add a warning message when options
  // `includeCorrectionTypes` and `includeCorrectionExplanations` are set to
  // true as those features are not yet supported by the API.
  if (auto pref_blocked_result = GetPrefBlockedResult()) {
    std::move(callback).Run(*pref_blocked_result);
    return;
  }
  if (!CheckAndFixLanguages(
          options, "Proofreader", AIProofreader::GetEnabledLanguageBaseCodes(),
          AIProofreader::GetDefaultSupportedLanguageBaseCodes())) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableUnsupportedLanguage);
    return;
  }
  CanCreateSession(optimization_guide::mojom::OnDeviceFeature::kProofreaderApi,
                   on_device_model::Capabilities(), std::move(callback));
}

void AIManager::CreateProofreader(
    mojo::PendingRemote<blink::mojom::AIManagerCreateProofreaderClient> client,
    blink::mojom::AIProofreaderCreateOptionsPtr options,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor) {
  if (!base::FeatureList::IsEnabled(blink::features::kAIProofreadingAPI)) {
    receivers_.ReportBadMessage("Feature not enabled");
    return;
  }
  // TODO(crbug.com/466425250): Enforce permissions policy.
  if (IsBlocked()) {
    receivers_.ReportBadMessage("Policy or user setting disabled");
    return;
  }
  if (!CheckAndFixLanguages(
          options, "Proofreader", AIProofreader::GetEnabledLanguageBaseCodes(),
          AIProofreader::GetDefaultSupportedLanguageBaseCodes())) {
    receivers_.ReportBadMessage("Unsupported language options");
    return;
  }

  CheckAndLogEligibility(
      browser_context_,
      optimization_guide::mojom::OnDeviceFeature::kProofreaderApi);

  if (!model_broker_client_) {
    mojo::Remote<blink::mojom::AIManagerCreateProofreaderClient> client_remote(
        std::move(client));
    on_device_ai::SendClientRemoteError(
        client_remote,
        blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
    return;
  }

  if (monitor) {
    model_broker_client_->AddModelDownloadProgressObserver(
        optimization_guide::ToUseCaseName(
            optimization_guide::mojom::OnDeviceFeature::kProofreaderApi),
        std::move(monitor));
  }

  auto callback =
      base::BindOnce(&AIManager::OnSessionCreated<
                         AIProofreader, blink::mojom::AIProofreader,
                         blink::mojom::AIManagerCreateProofreaderClient,
                         blink::mojom::AIProofreaderCreateOptionsPtr>,
                     weak_factory_.GetWeakPtr(), std::move(options),
                     /*initial_request=*/std::nullopt, std::move(client));
  model_broker_client_->CreateSession(
      optimization_guide::mojom::OnDeviceFeature::kProofreaderApi,
      ::optimization_guide::SessionConfigParams{}, std::move(callback));
}

// This is the method to get the info for AILanguageModel.
void AIManager::GetLanguageModelParams(
    GetLanguageModelParamsCallback callback) {
  if (!model_broker_client_) {
    std::move(callback).Run(nullptr);
    return;
  }

  model_broker_client_
      ->GetSubscriber(optimization_guide::mojom::OnDeviceFeature::kPromptApi)
      .GetClientIfAvailable(base::BindOnce(&GetLanguageModelParamsFromClient)
                                .Then(std::move(callback)));
}

void AIManager::CanCreateWriter(blink::mojom::AIWriterCreateOptionsPtr options,
                                CanCreateWriterCallback callback) {
  if (!base::FeatureList::IsEnabled(blink::features::kAIWriterAPI)) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableFeatureNotEnabled);
    return;
  }
  if (IsPermissionsPolicyBlocked(
          network::mojom::PermissionsPolicyFeature::kWriter)) {
    receivers_.ReportBadMessage("Permissions policy disabled");
    return;
  }
  if (auto pref_blocked_result = GetPrefBlockedResult()) {
    std::move(callback).Run(*pref_blocked_result);
    return;
  }
  if (!CheckAndFixLanguages(options, "Writer",
                            AIWriter::GetEnabledLanguageBaseCodes(),
                            AIWriter::GetDefaultSupportedLanguageBaseCodes())) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableUnsupportedLanguage);
    return;
  }

  if (base::FeatureList::IsEnabled(
          optimization_guide::kOptimizationGuideManifestBroker)) {
    CanCreateSessionWithConfig<
        optimization_guide::proto::WritingAssistanceApiFeatureConfig>(
        optimization_guide::mojom::OnDeviceFeature::kWritingAssistanceApi,
        on_device_model::Capabilities(), std::move(callback));
  } else {
    CanCreateSession(
        optimization_guide::mojom::OnDeviceFeature::kWritingAssistanceApi,
        on_device_model::Capabilities(), std::move(callback));
  }
}

void AIManager::CreateWriter(
    mojo::PendingRemote<blink::mojom::AIManagerCreateWriterClient> client,
    blink::mojom::AIWriterCreateOptionsPtr options,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor) {
  if (!base::FeatureList::IsEnabled(blink::features::kAIWriterAPI)) {
    receivers_.ReportBadMessage("Feature not enabled");
    return;
  }
  if (IsBlocked(network::mojom::PermissionsPolicyFeature::kWriter)) {
    receivers_.ReportBadMessage("Policy or user setting disabled");
    return;
  }
  if (!CheckAndFixLanguages(options, "Writer",
                            AIWriter::GetEnabledLanguageBaseCodes(),
                            AIWriter::GetDefaultSupportedLanguageBaseCodes())) {
    receivers_.ReportBadMessage("Unsupported language options");
    return;
  }

  CheckAndLogEligibility(
      browser_context_,
      optimization_guide::mojom::OnDeviceFeature::kWritingAssistanceApi);

  if (!model_broker_client_) {
    mojo::Remote<blink::mojom::AIManagerCreateWriterClient> client_remote(
        std::move(client));
    on_device_ai::SendClientRemoteError(
        client_remote,
        blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
    return;
  }

  optimization_guide::MultimodalMessage initial_request =
      AIWriter::ToInitialRequest(options);
  auto callback = base::BindOnce(
      &AIManager::OnSessionCreated<AIWriter, blink::mojom::AIWriter,
                                   blink::mojom::AIManagerCreateWriterClient,
                                   blink::mojom::AIWriterCreateOptionsPtr>,
      weak_factory_.GetWeakPtr(), std::move(options),
      std::move(initial_request), std::move(client));
  if (base::FeatureList::IsEnabled(
          optimization_guide::kOptimizationGuideManifestBroker)) {
    model_broker_client_->GetConfig(
        optimization_guide::mojom::OnDeviceFeature::kWritingAssistanceApi,
        base::BindOnce(
            &CreateSessionWithConfig<
                optimization_guide::proto::WritingAssistanceApiFeatureConfig>,
            model_broker_client_.get(), std::move(monitor),
            std::move(callback)));
  } else {
    if (monitor) {
      model_broker_client_->AddModelDownloadProgressObserver(
          optimization_guide::ToUseCaseName(
              optimization_guide::mojom::OnDeviceFeature::
                  kWritingAssistanceApi),
          std::move(monitor));
    }
    model_broker_client_->CreateSession(
        optimization_guide::mojom::OnDeviceFeature::kWritingAssistanceApi,
        ::optimization_guide::SessionConfigParams{}, std::move(callback));
  }
}

void AIManager::CanCreateRewriter(
    blink::mojom::AIRewriterCreateOptionsPtr options,
    CanCreateRewriterCallback callback) {
  if (!base::FeatureList::IsEnabled(blink::features::kAIRewriterAPI)) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableFeatureNotEnabled);
    return;
  }
  if (IsPermissionsPolicyBlocked(
          network::mojom::PermissionsPolicyFeature::kRewriter)) {
    receivers_.ReportBadMessage("Permissions policy disabled");
    return;
  }
  if (auto pref_blocked_result = GetPrefBlockedResult()) {
    std::move(callback).Run(*pref_blocked_result);
    return;
  }
  if (!CheckAndFixLanguages(
          options, "Rewriter", AIRewriter::GetEnabledLanguageBaseCodes(),
          AIRewriter::GetDefaultSupportedLanguageBaseCodes())) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableUnsupportedLanguage);
    return;
  }
  if (base::FeatureList::IsEnabled(
          optimization_guide::kOptimizationGuideManifestBroker)) {
    CanCreateSessionWithConfig<
        optimization_guide::proto::WritingAssistanceApiFeatureConfig>(
        optimization_guide::mojom::OnDeviceFeature::kWritingAssistanceApi,
        on_device_model::Capabilities(), std::move(callback));
  } else {
    CanCreateSession(
        optimization_guide::mojom::OnDeviceFeature::kWritingAssistanceApi,
        on_device_model::Capabilities(), std::move(callback));
  }
}

void AIManager::CreateRewriter(
    mojo::PendingRemote<blink::mojom::AIManagerCreateRewriterClient> client,
    blink::mojom::AIRewriterCreateOptionsPtr options,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor) {
  if (!base::FeatureList::IsEnabled(blink::features::kAIRewriterAPI)) {
    receivers_.ReportBadMessage("Feature not enabled");
    return;
  }
  if (IsBlocked(network::mojom::PermissionsPolicyFeature::kRewriter)) {
    receivers_.ReportBadMessage("Policy or user setting disabled");
    return;
  }
  if (!CheckAndFixLanguages(
          options, "Rewriter", AIRewriter::GetEnabledLanguageBaseCodes(),
          AIRewriter::GetDefaultSupportedLanguageBaseCodes())) {
    receivers_.ReportBadMessage("Unsupported language options");
    return;
  }

  CheckAndLogEligibility(
      browser_context_,
      optimization_guide::mojom::OnDeviceFeature::kWritingAssistanceApi);

  if (!model_broker_client_) {
    mojo::Remote<blink::mojom::AIManagerCreateRewriterClient> client_remote(
        std::move(client));
    on_device_ai::SendClientRemoteError(
        client_remote,
        blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
    return;
  }

  optimization_guide::MultimodalMessage initial_request =
      AIRewriter::ToInitialRequest(options);
  auto callback = base::BindOnce(
      &AIManager::OnSessionCreated<AIRewriter, blink::mojom::AIRewriter,
                                   blink::mojom::AIManagerCreateRewriterClient,
                                   blink::mojom::AIRewriterCreateOptionsPtr>,
      weak_factory_.GetWeakPtr(), std::move(options),
      std::move(initial_request), std::move(client));
  if (base::FeatureList::IsEnabled(
          optimization_guide::kOptimizationGuideManifestBroker)) {
    model_broker_client_->GetConfig(
        optimization_guide::mojom::OnDeviceFeature::kWritingAssistanceApi,
        base::BindOnce(
            &CreateSessionWithConfig<
                optimization_guide::proto::WritingAssistanceApiFeatureConfig>,
            model_broker_client_.get(), std::move(monitor),
            std::move(callback)));
  } else {
    if (monitor) {
      model_broker_client_->AddModelDownloadProgressObserver(
          optimization_guide::ToUseCaseName(
              optimization_guide::mojom::OnDeviceFeature::
                  kWritingAssistanceApi),
          std::move(monitor));
    }
    model_broker_client_->CreateSession(
        optimization_guide::mojom::OnDeviceFeature::kWritingAssistanceApi,
        ::optimization_guide::SessionConfigParams{}, std::move(callback));
  }
}

void AIManager::CanCreateSession(
    optimization_guide::mojom::OnDeviceFeature capability,
    on_device_model::Capabilities capabilities,
    CanCreateLanguageModelCallback callback) {
  if (!model_broker_client_) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableServiceNotRunning);
    return;
  }

  model_broker_client_->CheckAvailability(
      capability, capabilities,
      base::BindOnce(&AIManager::FinishCanCreateSession,
                     weak_factory_.GetWeakPtr(), std::move(callback)));
}

void AIManager::CanCreateSession(const std::string& use_case_string,
                                 on_device_model::Capabilities capabilities,
                                 CanCreateLanguageModelCallback callback) {
  if (!model_broker_client_) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableServiceNotRunning);
    return;
  }

  model_broker_client_->CheckAvailability(
      use_case_string, capabilities,
      base::BindOnce(&AIManager::FinishCanCreateSession,
                     weak_factory_.GetWeakPtr(), std::move(callback)));
}

void AIManager::FinishCanCreateSessionWithConfig(
    on_device_model::Capabilities capabilities,
    CanCreateLanguageModelCallback callback,
    UseCaseResolver resolver,
    std::optional<mojo_base::ProtoWrapper> wrapper) {
  std::optional<std::string> use_case = std::move(resolver).Run(wrapper);
  if (!use_case.has_value() || use_case->empty()) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableConfigNotAvailableForFeature);
    return;
  }
  model_broker_client_->CheckAvailability(
      *use_case, capabilities,
      base::BindOnce(&AIManager::FinishCanCreateSession,
                     weak_factory_.GetWeakPtr(), std::move(callback)));
}

template <typename FeatureConfigProto>
void AIManager::CanCreateSessionWithConfig(
    optimization_guide::mojom::OnDeviceFeature capability,
    on_device_model::Capabilities capabilities,
    CanCreateLanguageModelCallback callback,
    UseCaseResolver resolver) {
  if (!model_broker_client_) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableServiceNotRunning);
    return;
  }

  model_broker_client_->GetConfig(
      capability, base::BindOnce(&AIManager::FinishCanCreateSessionWithConfig,
                                 weak_factory_.GetWeakPtr(), capabilities,
                                 std::move(callback), std::move(resolver)));
}

template <typename FeatureConfigProto>
void AIManager::CanCreateSessionWithConfig(
    optimization_guide::mojom::OnDeviceFeature capability,
    on_device_model::Capabilities capabilities,
    CanCreateLanguageModelCallback callback) {
  CanCreateSessionWithConfig<FeatureConfigProto>(
      capability, capabilities, std::move(callback),
      base::BindOnce(&GetUseCaseFromFeatureConfig<FeatureConfigProto>));
}

void AIManager::FinishCanCreateSession(
    CanCreateLanguageModelCallback callback,
    optimization_guide::mojom::ModelUnavailableInfoPtr unavailable_info) {
  std::move(callback).Run(
      ConvertModelEligibilityReasonToModelAvailabilityCheckResult(
          unavailable_info));
}

// Owns an `OnDeviceSession` in `AIContextBoundObjectSet` during initial token
// counting and `SetInput()` prefill so document teardown, priority updates,
// and client disconnects apply before the final `AIContextBoundObject` exists.
class AIManager::PrefillingSession : public AIContextBoundObject {
 public:
  // Adds a `PrefillingSession` owning `session` to `context_bound_object_set`.
  static base::WeakPtr<PrefillingSession> Create(
      AIContextBoundObjectSet& context_bound_object_set,
      std::unique_ptr<optimization_guide::OnDeviceSession> session) {
    auto prefilling = base::WrapUnique(
        new PrefillingSession(context_bound_object_set, std::move(session)));
    base::WeakPtr<PrefillingSession> weak_prefilling =
        prefilling->weak_ptr_factory_.GetWeakPtr();
    context_bound_object_set.AddContextBoundObject(std::move(prefilling));
    return weak_prefilling;
  }

  // Removes `prefilling` from its set, destroying it, and returns its session.
  static std::unique_ptr<optimization_guide::OnDeviceSession> Take(
      PrefillingSession& prefilling) {
    std::unique_ptr<optimization_guide::OnDeviceSession> session =
        std::move(prefilling.session_);
    prefilling.RemoveFromSet();
    return session;
  }

  ~PrefillingSession() override = default;

  PrefillingSession(const PrefillingSession&) = delete;
  PrefillingSession& operator=(const PrefillingSession&) = delete;

  // AIContextBoundObject:
  void SetPriority(on_device_model::mojom::Priority priority) override {
    if (session_) {
      session_->SetPriority(priority);
    }
  }

  optimization_guide::OnDeviceSession* session() { return session_.get(); }

 private:
  PrefillingSession(
      AIContextBoundObjectSet& context_bound_object_set,
      std::unique_ptr<optimization_guide::OnDeviceSession> session)
      : AIContextBoundObject(context_bound_object_set),
        session_(std::move(session)) {}

  std::unique_ptr<optimization_guide::OnDeviceSession> session_;
  base::WeakPtrFactory<PrefillingSession> weak_ptr_factory_{this};
};

template <typename ContextBoundObjectType,
          typename ContextBoundObjectReceiverInterface,
          typename ClientRemoteInterface,
          typename CreateOptionsPtrType>
void AIManager::OnSessionCreated(
    CreateOptionsPtrType options,
    std::optional<optimization_guide::MultimodalMessage> initial_request,
    mojo::PendingRemote<ClientRemoteInterface> client,
    std::unique_ptr<optimization_guide::OnDeviceSession> session) {
  mojo::Remote<ClientRemoteInterface> client_remote(std::move(client));

  if (!session) {
    on_device_ai::SendClientRemoteError(
        client_remote,
        blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
    return;
  }

  OnModelSessionCreated(session->GetBaseModel());

  if (initial_request.has_value()) {
    base::WeakPtr<PrefillingSession> prefilling_session =
        PrefillingSession::Create(context_bound_object_set_,
                                  std::move(session));
    client_remote.set_disconnect_handler(base::BindOnce(
        &AIContextBoundObject::RemoveFromSet, prefilling_session));

    auto initial_request_copy = initial_request.value().Clone();
    prefilling_session->session()->GetInputSizeInTokens(
        initial_request.value().read(),
        base::BindOnce(
            &AIManager::OnGotInitialInputSizeInTokens<
                ContextBoundObjectType, ContextBoundObjectReceiverInterface,
                ClientRemoteInterface, CreateOptionsPtrType>,
            weak_factory_.GetWeakPtr(), std::move(options),
            std::move(initial_request_copy), std::move(client_remote),
            prefilling_session));
    return;
  }

  mojo::PendingRemote<ContextBoundObjectReceiverInterface> pending_remote;
  const uint32_t context_window = GetInputContextLimit(options, session.get());
  context_bound_object_set_.AddContextBoundObject(
      std::make_unique<ContextBoundObjectType>(
          context_bound_object_set_, std::move(session), std::move(options),
          pending_remote.InitWithNewPipeAndPassReceiver()));
  client_remote->OnResult(std::move(pending_remote), context_window,
                          /*context_usage=*/0);
}

template <typename ContextBoundObjectType,
          typename ContextBoundObjectReceiverInterface,
          typename ClientRemoteInterface,
          typename CreateOptionsPtrType>
void AIManager::OnGotInitialInputSizeInTokens(
    CreateOptionsPtrType options,
    optimization_guide::MultimodalMessage initial_request,
    mojo::Remote<ClientRemoteInterface> client_remote,
    base::WeakPtr<PrefillingSession> prefilling_session,
    std::optional<uint32_t> initial_input_size) {
  if (!prefilling_session) {
    return;
  }
  if (!initial_input_size.has_value()) {
    prefilling_session->RemoveFromSet();
    on_device_ai::SendClientRemoteError(
        client_remote,
        blink::mojom::AIManagerCreateClientError::kUnableToCalculateTokenSize);
    return;
  }
  // Both the input context (prefilled via SetInput() below) and any execution
  // input known now (but sent with each execution later) count toward the
  // context window.
  const uint32_t context_window =
      GetInputContextLimit(options, prefilling_session->session());
  if (*initial_input_size > context_window) {
    prefilling_session->RemoveFromSet();
    on_device_ai::SendClientRemoteError(
        client_remote,
        blink::mojom::AIManagerCreateClientError::kInitialInputTooLarge,
        blink::mojom::QuotaErrorInfo::New(*initial_input_size, context_window));
    return;
  }

  // Pre-append the prompt template / shared context to initialize the backend
  // session and cache the static prefix in the KV cache.
  prefilling_session->session()->SetInput(
      std::move(initial_request),
      base::BindOnce(
          &AIManager::OnInitialInputSet<
              ContextBoundObjectType, ContextBoundObjectReceiverInterface,
              ClientRemoteInterface, CreateOptionsPtrType>,
          weak_factory_.GetWeakPtr(), std::move(options),
          std::move(client_remote), prefilling_session, *initial_input_size));
}

template <typename ContextBoundObjectType,
          typename ContextBoundObjectReceiverInterface,
          typename ClientRemoteInterface,
          typename CreateOptionsPtrType>
void AIManager::OnInitialInputSet(
    CreateOptionsPtrType options,
    mojo::Remote<ClientRemoteInterface> client_remote,
    base::WeakPtr<PrefillingSession> prefilling_session,
    uint32_t context_usage,
    base::expected<size_t, optimization_guide::OnDeviceError> result) {
  if (!prefilling_session) {
    return;
  }
  if (!result.has_value()) {
    prefilling_session->RemoveFromSet();
    on_device_ai::SendClientRemoteError(
        client_remote,
        blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
    return;
  }

  std::unique_ptr<optimization_guide::OnDeviceSession> session =
      PrefillingSession::Take(*prefilling_session);
  mojo::PendingRemote<ContextBoundObjectReceiverInterface> pending_remote;
  const uint32_t context_window = GetInputContextLimit(options, session.get());
  context_bound_object_set_.AddContextBoundObject(
      std::make_unique<ContextBoundObjectType>(
          context_bound_object_set_, std::move(session), std::move(options),
          pending_remote.InitWithNewPipeAndPassReceiver()));
  client_remote->OnResult(std::move(pending_remote), context_window,
                          context_usage);
}

void AIManager::OnModelSessionCreated(
    optimization_guide::OnDeviceBaseModel base_model) {
#if BUILDFLAG(USE_ON_DEVICE_MODEL_SERVICE) && BUILDFLAG(GOOGLE_CHROME_BRANDING)
  if (auto* web_contents = content::WebContents::FromRenderFrameHost(
          rfh_.AsRenderFrameHostIfValid())) {
    if (auto* tab = tabs::TabInterface::MaybeGetFromContents(web_contents)) {
      if (auto* controller =
              AIPageActionController::From(tab->GetBrowserWindowInterface())) {
        controller->OnModelSessionCreated(base_model, tab);
      }
    }
  }
#endif
}

template <typename OptionsPtrType>
bool AIManager::CheckAndFixLanguages(
    OptionsPtrType& options,
    std::string_view api_name,
    const std::optional<base::flat_set<std::string>>& enabled,
    const base::flat_set<std::string>& default_supported) {
  LanguageSet languages = GetLanguages(options);
  if (!AreLanguagesEnabled(languages, enabled)) {
    MaybeLogUnsupportedLanguageError(api_name, enabled);
    return false;
  }
  if (!AreLanguagesEnabled(languages, default_supported)) {
    MaybeLogExperimentalLanguageWarning(api_name, default_supported);
  }
  if (!options || !CheckAndFixOutputLanguage(options, languages)) {
    MaybeLogMissingOutputLanguageWarning(api_name, enabled);
  }
  return true;
}

std::optional<blink::mojom::ModelAvailabilityCheckResult>
AIManager::GetPrefBlockedResult() {
  PrefService* local_state = g_browser_process->local_state();
  // chromeenterprise.google/policies/#GenAILocalFoundationalModelSettings
  if (optimization_guide::model_execution::prefs::
          GetGenAILocalFoundationalModelEnterprisePolicySettings(local_state) ==
      optimization_guide::model_execution::prefs::
          GenAILocalFoundationalModelEnterprisePolicySettings::kDisallowed) {
    return blink::mojom::ModelAvailabilityCheckResult::
        kUnavailableEnterprisePolicyDisabled;
  }

  PrefService* profile_prefs =
      Profile::FromBrowserContext(browser_context_)->GetPrefs();
  // chromeenterprise.google/policies/#BuiltInAIAPIsEnabled
  if (!profile_prefs->GetBoolean(policy::policy_prefs::kBuiltInAIAPIsEnabled)) {
    return blink::mojom::ModelAvailabilityCheckResult::
        kUnavailableEnterprisePolicyDisabled;
  }

  // chrome://settings/ai "On-device AI" user toggle.
  if (!local_state->GetBoolean(
          optimization_guide::model_execution::prefs::localstate::
              kOnDeviceAiUserSettingsEnabled)) {
    MaybeLogOnDeviceAiSettingsDisabledWarning();
    return blink::mojom::ModelAvailabilityCheckResult::
        kUnavailableFeatureNotEnabled;
  }

  return std::nullopt;
}

bool AIManager::IsPermissionsPolicyBlocked(
    network::mojom::PermissionsPolicyFeature feature) {
  auto* rfh = rfh_.AsRenderFrameHostIfValid();
  return rfh && !rfh->IsFeatureEnabled(feature);
}

bool AIManager::IsBlocked(
    std::optional<network::mojom::PermissionsPolicyFeature> feature) {
  if (feature.has_value() && IsPermissionsPolicyBlocked(feature.value())) {
    return true;
  }
  return GetPrefBlockedResult().has_value();
}

void AIManager::CanCreateSemanticEmbedder(
    blink::mojom::AISemanticEmbedderCreateOptionsPtr options,
    CanCreateSemanticEmbedderCallback callback) {
  if (!base::FeatureList::IsEnabled(blink::features::kAIEmbeddingsAPI)) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableFeatureNotEnabled);
    return;
  }

  if (IsPermissionsPolicyBlocked(
          network::mojom::PermissionsPolicyFeature::kSemanticEmbedder)) {
    receivers_.ReportBadMessage("Permissions policy disabled");
    return;
  }

  if (auto pref_blocked_result = GetPrefBlockedResult()) {
    std::move(callback).Run(*pref_blocked_result);
    return;
  }

  if (!profile_has_optimization_guide_keyed_service_) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableServiceNotRunning);
    return;
  }

  if (!semantic_embedder::SupportsEmbeddingSpace(options->embedding_space)) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableUnsupportedEmbeddingSpace);
    return;
  }

  auto* service_launcher = AISemanticEmbedderServiceLauncher::Get();

  if (!service_launcher->controller()->IsModelAvailable()) {
    std::move(callback).Run(
        blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
    return;
  }

  // Reject if the crash limit is reached
  if (!service_launcher->AllowedToLaunch()) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableTooManyRecentCrashes);
    return;
  }

  std::move(callback).Run(
      blink::mojom::ModelAvailabilityCheckResult::kAvailable);
}

void AIManager::CreateSemanticEmbedder(
    mojo::PendingRemote<blink::mojom::AIManagerCreateSemanticEmbedderClient>
        client,
    blink::mojom::AISemanticEmbedderCreateOptionsPtr options,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor) {
  if (!base::FeatureList::IsEnabled(blink::features::kAIEmbeddingsAPI)) {
    receivers_.ReportBadMessage("Feature not enabled");
    return;
  }

  if (IsBlocked(network::mojom::PermissionsPolicyFeature::kSemanticEmbedder)) {
    receivers_.ReportBadMessage("Policy or user setting disabled");
    return;
  }

  if (!semantic_embedder::SupportsEmbeddingSpace(options->embedding_space)) {
    receivers_.ReportBadMessage("Unsupported embedding space");
    return;
  }

  if (!profile_has_optimization_guide_keyed_service_ ||
      !AISemanticEmbedderServiceLauncher::Get()->AllowedToLaunch()) {
    mojo::Remote<blink::mojom::AIManagerCreateSemanticEmbedderClient>
        client_remote(std::move(client));
    client_remote->OnError(
        blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
    return;
  }

  if (monitor) {
    AISemanticEmbedderServiceLauncher::Get()->AddDownloadObserver(
        std::move(monitor));
  }

  AISemanticEmbedderServiceLauncher::Get()->WaitForModelAvailable(
      base::BindOnce(&AIManager::OnSemanticEmbedderModelReady,
                     weak_factory_.GetWeakPtr(), std::move(client)));
}

void AIManager::OnSemanticEmbedderModelReady(
    mojo::PendingRemote<blink::mojom::AIManagerCreateSemanticEmbedderClient>
        client) {
  mojo::Remote<blink::mojom::AIManagerCreateSemanticEmbedderClient>
      client_remote(std::move(client));
  auto* service_launcher = AISemanticEmbedderServiceLauncher::Get();

  if (!service_launcher->controller()->IsModelAvailable()) {
    client_remote->OnError(
        blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
    return;
  }

  if (!service_launcher->AllowedToLaunch()) {
    client_remote->OnError(
        blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
    return;
  }

  mojo::PendingRemote<blink::mojom::AISemanticEmbedder> pending_remote;
  context_bound_object_set_.AddContextBoundObject(
      std::make_unique<AISemanticEmbedder>(
          context_bound_object_set_,
          *service_launcher->controller()->GetEmbedder(),
          pending_remote.InitWithNewPipeAndPassReceiver()));
  client_remote->OnResult(std::move(pending_remote),
                          blink::mojom::AISemanticEmbedderInfo::New(
                              service_launcher->input_window_size()));
}

void AIManager::GetSupportedEmbeddingSpaces(
    GetSupportedEmbeddingSpacesCallback callback) {
  // Unlike CanCreateSemanticEmbedder(), ignores the crash limit and the
  // download state: they affect availability(), not the list of spaces.
  if (!base::FeatureList::IsEnabled(blink::features::kAIEmbeddingsAPI)) {
    std::move(callback).Run({});
    return;
  }

  if (IsPermissionsPolicyBlocked(
          network::mojom::PermissionsPolicyFeature::kSemanticEmbedder)) {
    receivers_.ReportBadMessage("Permissions policy disabled");
    return;
  }

  if (GetPrefBlockedResult().has_value() ||
      !profile_has_optimization_guide_keyed_service_) {
    std::move(callback).Run({});
    return;
  }

  std::vector<blink::mojom::AISemanticEmbedderSpaceInfoPtr> supported_spaces;
  for (const auto& space : semantic_embedder::GetSupportedEmbeddingSpaces()) {
    supported_spaces.push_back(blink::mojom::AISemanticEmbedderSpaceInfo::New(
        std::string(space.name), space.shutdown_date));
  }
  std::move(callback).Run(std::move(supported_spaces));
}

#if !BUILDFLAG(IS_ANDROID)
base::expected<DecisionModelSchemaCompiler::CompiledSchema,
               blink::mojom::ModelAvailabilityCheckResult>
AIManager::CheckDecisionModelOptions(
    blink::mojom::AIDecisionModelCreateOptionsPtr& options,
    bool require_questions) {
  CHECK(options);
  const std::vector<DecisionModelBackend> enabled =
      GetEnabledDecisionModelBackends();
  if (!options->backend && !enabled.empty()) {
    options->backend = enabled.front();
  }
  if (!options->backend || !std::ranges::contains(enabled, *options->backend)) {
    // Blink only creates after `CanCreateDecisionModel()` reports the API as
    // available, which it never does when the backend is disabled.
    if (require_questions) {
      receivers_.ReportBadMessage("Decisions API backend unavailable");
    }
    return base::unexpected(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableFeatureNotEnabled);
  }
  // TODO(crbug.com/565849508): Track supported languages for DecisionModel.
  if (!CheckAndFixLanguages(
          options, "DecisionModel",
          AILanguageModel::GetEnabledLanguageBaseCodes(),
          AILanguageModel::GetDefaultSupportedLanguageBaseCodes())) {
    if (require_questions) {
      receivers_.ReportBadMessage("Unsupported language options");
    }
    return base::unexpected(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableUnsupportedLanguage);
  }
  // `availability()` may be called without a schema.
  if (!require_questions && options->questions.empty()) {
    return DecisionModelSchemaCompiler::CompiledSchema();
  }
  auto schema = DecisionModelSchemaCompiler::Compile(options->questions);
  if (!schema.has_value()) {
    // The renderer enforces the same rules before calling into the browser.
    receivers_.ReportBadMessage(schema.error());
    return base::unexpected(
        blink::mojom::ModelAvailabilityCheckResult::kUnavailableUnknown);
  }
  return std::move(schema).value();
}
#endif  // !BUILDFLAG(IS_ANDROID)

void AIManager::CanCreateDecisionModel(
    blink::mojom::AIDecisionModelCreateOptionsPtr options,
    CanCreateDecisionModelCallback callback) {
#if !BUILDFLAG(IS_ANDROID)
  if (!base::FeatureList::IsEnabled(blink::features::kAIDecisionModelAPI)) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableFeatureNotEnabled);
    return;
  }
  // TODO(crbug.com/565849508): Use a decision-specific permissions policy.
  if (IsPermissionsPolicyBlocked(
          network::mojom::PermissionsPolicyFeature::kLanguageModel)) {
    receivers_.ReportBadMessage("Permissions policy disabled");
    return;
  }
  if (auto pref_blocked_result = GetPrefBlockedResult()) {
    std::move(callback).Run(*pref_blocked_result);
    return;
  }
  auto schema = CheckDecisionModelOptions(options, /*require_questions=*/false);
  if (!schema.has_value()) {
    std::move(callback).Run(schema.error());
    return;
  }
  switch (*options->backend) {
    case DecisionModelBackend::kLanguageModel:
      // Same foundation model and use case as the Prompt API, resolved from its
      // feature config, which is also what picks the model version (e.g. Gemma
      // 4).
      CanCreateSessionWithConfig<
          optimization_guide::proto::PromptApiFeatureConfig>(
          optimization_guide::mojom::OnDeviceFeature::kPromptApi,
          on_device_model::Capabilities(), std::move(callback));
      return;
    case DecisionModelBackend::kEmbeddingGemmaV1: {
      auto* service_launcher = AISemanticEmbedderServiceLauncher::Get();
      if (!service_launcher->AllowedToLaunch()) {
        std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                    kUnavailableTooManyRecentCrashes);
        return;
      }
      if (!service_launcher->controller()->IsModelAvailable()) {
        std::move(callback).Run(
            blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
        return;
      }
      std::move(callback).Run(
          blink::mojom::ModelAvailabilityCheckResult::kAvailable);
      return;
    }
    case DecisionModelBackend::kLayaEnWint8:
    case DecisionModelBackend::kLayaMlWint8: {
      if (FindExceedingLayaOptionCount(*schema).has_value()) {
        std::move(callback).Run(
            blink::mojom::ModelAvailabilityCheckResult::kUnavailableUnknown);
        return;
      }
      // A downloaded model without the decision interface fails `create()`.
      // TODO(crbug.com/594795816): Check the decision interface before
      // downloading, e.g. via `ModelBroker::CheckAvailability()`.
      const std::string use_case = GetLayaUseCase(*options->backend);
      CanCreateSession(
          use_case, on_device_model::Capabilities(),
          base::BindOnce(
              [](base::WeakPtr<AIManager> self, const std::string& use_case,
                 CanCreateDecisionModelCallback callback,
                 blink::mojom::ModelAvailabilityCheckResult result) {
                if (!self) {
                  return;
                }
                if (result !=
                    blink::mojom::ModelAvailabilityCheckResult::kAvailable) {
                  std::move(callback).Run(result);
                  return;
                }
                self->model_broker_client_->GetSubscriber(use_case)
                    .GetClientIfAvailable(base::BindOnce(
                        [](CanCreateDecisionModelCallback callback,
                           base::WeakPtr<optimization_guide::ModelClient>
                               model_client) {
                          std::move(callback).Run(
                              model_client &&
                                      model_client->supports_decision_sessions()
                                  ? blink::mojom::ModelAvailabilityCheckResult::
                                        kAvailable
                                  : blink::mojom::ModelAvailabilityCheckResult::
                                        kUnavailableUnknown);
                        },
                        std::move(callback)));
              },
              weak_factory_.GetWeakPtr(), use_case, std::move(callback)));
      return;
    }
  }
#else
  std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                              kUnavailableFeatureNotEnabled);
#endif  // !BUILDFLAG(IS_ANDROID)
}

void AIManager::CreateDecisionModel(
    mojo::PendingRemote<blink::mojom::AIManagerCreateDecisionModelClient>
        client,
    blink::mojom::AIDecisionModelCreateOptionsPtr options,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor) {
#if !BUILDFLAG(IS_ANDROID)
  CHECK(options);
  if (!base::FeatureList::IsEnabled(blink::features::kAIDecisionModelAPI)) {
    receivers_.ReportBadMessage("Feature not enabled");
    return;
  }
  // TODO(crbug.com/565849508): Use a decision-specific permissions policy.
  if (IsBlocked(network::mojom::PermissionsPolicyFeature::kLanguageModel)) {
    receivers_.ReportBadMessage("Policy or user setting disabled");
    return;
  }
  auto schema = CheckDecisionModelOptions(options, /*require_questions=*/true);
  if (!schema.has_value()) {
    return;
  }
  const DecisionModelBackend backend = *options->backend;
  switch (backend) {
    case DecisionModelBackend::kLanguageModel:
      CreateLanguageModelDecisionModel(
          std::move(client), std::move(schema).value(), std::move(monitor));
      return;
    case DecisionModelBackend::kEmbeddingGemmaV1:
      CreateEmbeddingGemmaV1DecisionModel(
          std::move(client), std::move(schema).value(), std::move(monitor));
      return;
    case DecisionModelBackend::kLayaEnWint8:
    case DecisionModelBackend::kLayaMlWint8:
      CreateLayaDecisionModel(backend, std::move(client),
                              std::move(schema).value(), std::move(monitor));
      return;
  }
#else
  on_device_ai::SendClientRemoteError(
      mojo::Remote<blink::mojom::AIManagerCreateDecisionModelClient>(
          std::move(client)),
      blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
#endif  // !BUILDFLAG(IS_ANDROID)
}

#if !BUILDFLAG(IS_ANDROID)
void AIManager::CreateLanguageModelDecisionModel(
    mojo::PendingRemote<blink::mojom::AIManagerCreateDecisionModelClient>
        client,
    DecisionModelSchemaCompiler::CompiledSchema schema,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor) {
  if (!model_broker_client_) {
    on_device_ai::SendClientRemoteError(
        mojo::Remote<blink::mojom::AIManagerCreateDecisionModelClient>(
            std::move(client)),
        blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
    return;
  }

  // TODO(crbug.com/565849508): Use a Decisions API `OnDeviceFeature` instead of
  // the Prompt API's, here and in `CanCreateDecisionModel()`.
  CheckAndLogEligibility(
      browser_context_, optimization_guide::mojom::OnDeviceFeature::kPromptApi);

  // Same foundation model and use case as the Prompt API.
  model_broker_client_->GetConfig(
      optimization_guide::mojom::OnDeviceFeature::kPromptApi,
      base::BindOnce(
          &RequestAssetsAndWaitForClientWithConfig<
              optimization_guide::proto::PromptApiFeatureConfig>,
          model_broker_client_.get(), std::move(monitor),
          base::BindOnce(&AIManager::OnDecisionModelLanguageModelReady,
                         weak_factory_.GetWeakPtr(), std::move(client),
                         std::move(schema))));
}

void AIManager::OnDecisionModelLanguageModelReady(
    mojo::PendingRemote<blink::mojom::AIManagerCreateDecisionModelClient>
        client,
    DecisionModelSchemaCompiler::CompiledSchema schema,
    base::WeakPtr<optimization_guide::ModelClient> model_client) {
  mojo::Remote<blink::mojom::AIManagerCreateDecisionModelClient> client_remote(
      std::move(client));
  if (!model_client) {
    on_device_ai::SendClientRemoteError(
        client_remote,
        blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
    return;
  }

  mojo::PendingRemote<blink::mojom::AIDecisionModel> pending_remote;
  auto receiver = pending_remote.InitWithNewPipeAndPassReceiver();
  // Replies to the client once the model is ready, or with its create error.
  auto on_ready = base::BindOnce(
      [](mojo::Remote<blink::mojom::AIManagerCreateDecisionModelClient>
             client_remote,
         mojo::PendingRemote<blink::mojom::AIDecisionModel> pending_remote,
         std::optional<blink::mojom::AIManagerCreateClientError> error,
         blink::mojom::QuotaErrorInfoPtr quota_error_info) {
        if (error) {
          on_device_ai::SendClientRemoteError(client_remote, *error,
                                              std::move(quota_error_info));
          return;
        }
        client_remote->OnSessionCreated(std::move(pending_remote));
      },
      std::move(client_remote), std::move(pending_remote));
  const auto base_model = model_client->base_model();
  context_bound_object_set_.AddContextBoundObject(
      std::make_unique<AILanguageModelDecisionModel>(
          context_bound_object_set_, std::move(schema), std::move(model_client),
          std::move(receiver), std::move(on_ready)));
  OnModelSessionCreated(base_model);
}

void AIManager::CreateEmbeddingGemmaV1DecisionModel(
    mojo::PendingRemote<blink::mojom::AIManagerCreateDecisionModelClient>
        client,
    DecisionModelSchemaCompiler::CompiledSchema schema,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor) {
  auto* service_launcher = AISemanticEmbedderServiceLauncher::Get();
  if (!service_launcher->AllowedToLaunch()) {
    on_device_ai::SendClientRemoteError(
        mojo::Remote<blink::mojom::AIManagerCreateDecisionModelClient>(
            std::move(client)),
        blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
    return;
  }

  if (monitor) {
    service_launcher->AddDownloadObserver(std::move(monitor));
  }

  service_launcher->WaitForModelAvailable(base::BindOnce(
      &AIManager::OnDecisionModelEmbedderReady, weak_factory_.GetWeakPtr(),
      std::move(client), std::move(schema)));
}

void AIManager::OnDecisionModelEmbedderReady(
    mojo::PendingRemote<blink::mojom::AIManagerCreateDecisionModelClient>
        client,
    DecisionModelSchemaCompiler::CompiledSchema schema) {
  auto* service_launcher = AISemanticEmbedderServiceLauncher::Get();
  if (!service_launcher->controller()->IsModelAvailable() ||
      !service_launcher->AllowedToLaunch() ||
      !service_launcher->controller()->GetEmbedder()) {
    on_device_ai::SendClientRemoteError(
        mojo::Remote<blink::mojom::AIManagerCreateDecisionModelClient>(
            std::move(client)),
        blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
    return;
  }

  context_bound_object_set_.AddContextBoundObject(
      std::make_unique<AIEmbeddingGemmaV1DecisionModel>(
          context_bound_object_set_, std::move(schema),
          *service_launcher->controller()->GetEmbedder(), std::move(client)));
}

void AIManager::CreateLayaDecisionModel(
    DecisionModelBackend backend,
    mojo::PendingRemote<blink::mojom::AIManagerCreateDecisionModelClient>
        client,
    DecisionModelSchemaCompiler::CompiledSchema schema,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor) {
  if (std::optional<size_t> exceeding_options =
          FindExceedingLayaOptionCount(schema)) {
    on_device_ai::SendClientRemoteError(
        mojo::Remote<blink::mojom::AIManagerCreateDecisionModelClient>(
            std::move(client)),
        blink::mojom::AIManagerCreateClientError::kInitialInputTooLarge,
        blink::mojom::QuotaErrorInfo::New(*exceeding_options,
                                          AILayaDecisionModel::kMaxOptions));
    return;
  }
  if (!model_broker_client_) {
    on_device_ai::SendClientRemoteError(
        mojo::Remote<blink::mojom::AIManagerCreateDecisionModelClient>(
            std::move(client)),
        blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
    return;
  }

  RequestAssetsAndWaitForClient(
      model_broker_client_.get(), GetLayaUseCase(backend), std::move(monitor),
      base::BindOnce(&AIManager::OnDecisionModelLayaReady,
                     weak_factory_.GetWeakPtr(), std::move(client),
                     std::move(schema)));
}

void AIManager::OnDecisionModelLayaReady(
    mojo::PendingRemote<blink::mojom::AIManagerCreateDecisionModelClient>
        client,
    DecisionModelSchemaCompiler::CompiledSchema schema,
    base::WeakPtr<optimization_guide::ModelClient> model_client) {
  mojo::Remote<blink::mojom::AIManagerCreateDecisionModelClient> client_remote(
      std::move(client));
  if (!model_client || !model_client->supports_decision_sessions()) {
    on_device_ai::SendClientRemoteError(
        client_remote,
        blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
    return;
  }

  mojo::PendingRemote<blink::mojom::AIDecisionModel> pending_remote;
  context_bound_object_set_.AddContextBoundObject(
      std::make_unique<AILayaDecisionModel>(
          context_bound_object_set_, std::move(schema), model_client,
          pending_remote.InitWithNewPipeAndPassReceiver()));
  client_remote->OnSessionCreated(std::move(pending_remote));
}
#endif  // !BUILDFLAG(IS_ANDROID)

void AIManager::RenderWidgetHostVisibilityChanged(
    content::RenderWidgetHost* widget_host,
    bool became_visible) {
  context_bound_object_set_.SetPriority(
      became_visible ? on_device_model::mojom::Priority::kForeground
                     : on_device_model::mojom::Priority::kBackground);
}

void AIManager::RenderWidgetHostDestroyed(
    content::RenderWidgetHost* widget_host) {
  CHECK(widget_observer_.IsObservingSource(widget_host),
        base::NotFatalUntil::M161);
  widget_observer_.Reset();
}

void AIManager::MaybeLogMissingOutputLanguageWarning(
    const std::string_view api_name,
    const std::optional<base::flat_set<std::string>>& enabled_languages) {
  auto* rfh = rfh_.AsRenderFrameHostIfValid();
  if (!rfh || did_log_missing_output_language_warning_) {
    return;
  }
  did_log_missing_output_language_warning_ = true;
  auto list =
      enabled_languages ? base::JoinString(*enabled_languages, ", ") : "*";
  rfh->AddMessageToConsole(
      blink::mojom::ConsoleMessageLevel::kWarning,
      base::StringPrintf(kEmptyOutputLanguageWarning, api_name, list));
}

void AIManager::MaybeLogUnsupportedLanguageError(
    const std::string_view api_name,
    const std::optional<base::flat_set<std::string>>& enabled_languages) {
  auto* rfh = rfh_.AsRenderFrameHostIfValid();
  if (!rfh || did_log_unsupported_language_error_) {
    return;
  }
  did_log_unsupported_language_error_ = true;
  auto list =
      enabled_languages ? base::JoinString(*enabled_languages, ", ") : "*";
  rfh->AddMessageToConsole(
      blink::mojom::ConsoleMessageLevel::kError,
      base::StringPrintf(kUnsupportedLanguageError, api_name, list));
}

void AIManager::MaybeLogExperimentalLanguageWarning(
    const std::string_view api_name,
    const base::flat_set<std::string>& default_supported_languages) {
  auto* rfh = rfh_.AsRenderFrameHostIfValid();
  if (!rfh || did_log_experimental_language_warning_) {
    return;
  }
  did_log_experimental_language_warning_ = true;
  auto list = base::JoinString(default_supported_languages, ", ");
  rfh->AddMessageToConsole(
      blink::mojom::ConsoleMessageLevel::kWarning,
      base::StringPrintf(kExperimentalLanguageWarning, api_name, list));
}

void AIManager::MaybeLogSpeedPreferenceMarkdownWarning() {
  auto* rfh = rfh_.AsRenderFrameHostIfValid();
  if (!rfh || did_log_speed_preference_markdown_warning_) {
    return;
  }
  did_log_speed_preference_markdown_warning_ = true;
  rfh->AddMessageToConsole(blink::mojom::ConsoleMessageLevel::kWarning,
                           kSpeedPreferenceMarkdownWarning);
}

void AIManager::MaybeLogOnDeviceAiSettingsDisabledWarning() {
  auto* rfh = rfh_.AsRenderFrameHostIfValid();
  if (!rfh || did_log_on_device_ai_settings_disabled_warning_) {
    return;
  }
  did_log_on_device_ai_settings_disabled_warning_ = true;
  rfh->AddMessageToConsole(blink::mojom::ConsoleMessageLevel::kWarning,
                           kOnDeviceAiSettingsDisabledWarning);
}
