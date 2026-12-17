// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/ai/echo_ai_manager_impl.h"

#include <cstdint>
#include <optional>
#include <vector>

#include "base/feature_list.h"
#include "base/no_destructor.h"
#include "base/supports_user_data.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/language/core/common/locale_util.h"
#include "content/browser/ai/echo_ai_language_model.h"
#include "content/browser/ai/echo_ai_proofreader.h"
#include "content/browser/ai/echo_ai_rewriter.h"
#include "content/browser/ai/echo_ai_semantic_embedder.h"
#include "content/browser/ai/echo_ai_summarizer.h"
#include "content/browser/ai/echo_ai_writer.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "services/on_device_model/public/cpp/features.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/mojom/ai/ai_common.mojom.h"
#include "third_party/blink/public/mojom/ai/ai_language_model.mojom.h"
#include "third_party/blink/public/mojom/ai/ai_semantic_embedder.mojom.h"

#if !BUILDFLAG(IS_ANDROID)
#include "content/browser/ai/echo_ai_decision_model.h"
#endif

namespace content {

namespace {

const int kMockDownloadPreparationTimeMillisecond = 300;
const int kMockModelSizeBytes = 0x10000;

// Semantic Embedder web tests ask for this space to exercise the unsupported
// path; every other name is served.
constexpr char kEchoUnsupportedEmbeddingSpace[] = "unsupported-embedding-space";

// The spaces SemanticEmbedder.params() lists in content_shell. The first is
// the space the web tests create with (kEmbeddingSpace in
// external/wpt/ai/resources/util.js, the same name Chrome serves); the second
// is dated so the shutdownDate path is exercised end to end.
constexpr char kEchoEmbeddingSpace[] = "embeddinggemma-300m";
constexpr char kEchoDeprecatedEmbeddingSpace[] =
    "echo-deprecated-embedding-space";
// 2100-01-01T00:00:00Z, far enough out that no test reaches it.
constexpr int64_t kEchoDeprecatedEmbeddingSpaceShutdownMs = 4102444800000;

using blink::mojom::AILanguageCodePtr;

// TODO(crbug.com/394109104): This is duplicated from chrome AIManager in order
// to keep the consistent wpt results run from CQ, which currently only supports
// running wpt_internal/ tests on content_shell, using content EchoAIManager.
// If there is enough divergence in two AI Managers' code, it should be
// refactored to share the common code or use subclasses.
auto is_language_supported = [](const AILanguageCodePtr& language) {
  return language->code.empty() ||
         language::ExtractBaseLanguage(language->code) == "en";
};

bool IsLanguagesSupported(const std::vector<AILanguageCodePtr>& languages) {
  return std::ranges::all_of(languages, is_language_supported);
}

bool SupportedLanguages(const std::vector<AILanguageCodePtr>& input,
                        const std::vector<AILanguageCodePtr>& context,
                        const AILanguageCodePtr& output) {
  return IsLanguagesSupported(input) && IsLanguagesSupported(context) &&
         is_language_supported(output);
}

// Returns whether optional LanguageModel expected_inputs or expected_outputs
// vectors contain only supported languages. Returns true for absent languages.
bool AreExpectedLanguagesSupported(
    const std::optional<std::vector<blink::mojom::AILanguageModelExpectedPtr>>&
        expected_vector) {
  if (!expected_vector) {
    return true;
  }
  for (const auto& expected_entry : expected_vector.value()) {
    if (expected_entry->languages.has_value() &&
        !IsLanguagesSupported(expected_entry->languages.value())) {
      return false;
    }
  }
  return true;
}

// Returns whether `options` contains any unsupported AILanguageModelPromptType.
bool HasUnsupportedType(
    const blink::mojom::AILanguageModelCreateOptionsPtr& options) {
  bool has_unsupported_type = false;
  if (options) {
    if (options->expected_inputs.has_value()) {
      for (const auto& expected_input : options->expected_inputs.value()) {
        // Allow kText always.
        if (expected_input->type ==
            blink::mojom::AILanguageModelPromptType::kText) {
          continue;
        }
        // Allow tool types when tool use is enabled.
        if ((expected_input->type ==
                 blink::mojom::AILanguageModelPromptType::kToolCall ||
             expected_input->type ==
                 blink::mojom::AILanguageModelPromptType::kToolResponse) &&
            base::FeatureList::IsEnabled(
                blink::features::kAIPromptAPIToolUse)) {
          continue;
        }
        // Allow multimodal types when multimodal feature is enabled.
        if ((expected_input->type ==
                 blink::mojom::AILanguageModelPromptType::kImage ||
             expected_input->type ==
                 blink::mojom::AILanguageModelPromptType::kAudio) &&
            base::FeatureList::IsEnabled(
                blink::features::kAIPromptAPIMultimodalInput)) {
          continue;
        }
        // If we get here, the type is unsupported.
        has_unsupported_type = true;
        break;
      }
    }
    if (options->expected_outputs.has_value()) {
      for (const auto& expected_output : options->expected_outputs.value()) {
        // Allow kText always.
        if (expected_output->type ==
            blink::mojom::AILanguageModelPromptType::kText) {
          continue;
        }
        // Allow kToolCall when tool use is enabled.
        if (expected_output->type ==
                blink::mojom::AILanguageModelPromptType::kToolCall &&
            base::FeatureList::IsEnabled(
                blink::features::kAIPromptAPIToolUse)) {
          continue;
        }
        // All other output types are unsupported.
        has_unsupported_type = true;
        break;
      }
    }
    if (options->thinking_effort.has_value() &&
        *options->thinking_effort !=
            blink::mojom::AILanguageModelThinkingEffort::kNone &&
        !base::FeatureList::IsEnabled(
            blink::features::kAIPromptAPIThinkingMode)) {
      has_unsupported_type = true;
    }
  }
  return has_unsupported_type;
}

}  // namespace

EchoAIManagerImpl::EchoAIManagerImpl() = default;

EchoAIManagerImpl::~EchoAIManagerImpl() = default;

// static
void EchoAIManagerImpl::Create(
    mojo::PendingReceiver<blink::mojom::AIManager> receiver) {
  static base::NoDestructor<EchoAIManagerImpl> ai;
  ai->receivers_.Add(ai.get(), std::move(receiver));
}

void EchoAIManagerImpl::CanCreateLanguageModel(
    blink::mojom::AILanguageModelCreateOptionsPtr options,
    CanCreateLanguageModelCallback callback) {
  if (HasUnsupportedType(options)) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableModelAdaptationNotAvailable);
    return;
  }
  if (options && (!AreExpectedLanguagesSupported(options->expected_inputs) ||
                  !AreExpectedLanguagesSupported(options->expected_outputs))) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableUnsupportedLanguage);
    return;
  }

  std::move(callback).Run(
      IsModelDownloadedForCurrentReciever()
          ? blink::mojom::ModelAvailabilityCheckResult::kAvailable
          : blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
}

void EchoAIManagerImpl::CreateLanguageModel(
    mojo::PendingRemote<blink::mojom::AIManagerCreateLanguageModelClient>
        client,
    blink::mojom::AILanguageModelCreateOptionsPtr options,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor) {
  mojo::Remote<blink::mojom::AIManagerCreateLanguageModelClient> client_remote(
      std::move(client));

  size_t initial_size = 0;
  for (const auto& initial_prompt : options->initial_prompts) {
    for (const auto& content : initial_prompt->content) {
      if (content->is_text()) {
        initial_size += content->get_text().size();
      } else {
        initial_size += 100;  // TODO(crbug.com/415304330): Improve estimate.
      }
      if (initial_size > kMaxContextSizeInTokens) {
        client_remote->OnError(
            blink::mojom::AIManagerCreateClientError::kInitialInputTooLarge,
            blink::mojom::QuotaErrorInfo::New(initial_size,
                                              kMaxContextSizeInTokens));
        return;
      }
    }
  }

  if (HasUnsupportedType(options)) {
    client_remote->OnError(
        blink::mojom::AIManagerCreateClientError::kUnableToCreateSession,
        /*quota_error_info=*/nullptr);
    return;
  }
  if (options && (!AreExpectedLanguagesSupported(options->expected_inputs) ||
                  !AreExpectedLanguagesSupported(options->expected_outputs))) {
    receivers_.ReportBadMessage("Unsupported language options");
    return;
  }
  base::flat_set<blink::mojom::AILanguageModelPromptType> enabled_input_types;
  if (options->expected_inputs.has_value()) {
    for (const auto& expected_input : options->expected_inputs.value()) {
      enabled_input_types.insert(expected_input->type);
    }
  }
  base::flat_set<blink::mojom::AILanguageModelPromptType> enabled_output_types =
      {blink::mojom::AILanguageModelPromptType::kText};
  if (options->expected_outputs.has_value()) {
    for (const auto& expected_output : options->expected_outputs.value()) {
      enabled_output_types.insert(expected_output->type);
    }
  }

  // Extract tools from options, defaulting to an empty vector.
  std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools =
      *(std::move(options->tools).or_else([] {
        // Return an engaged optional holding a default-constructed vector.
        return decltype(options->tools)(std::in_place);
      }));

  const blink::mojom::AILanguageModelThinkingEffort thinking_effort =
      options->thinking_effort.value_or(
          blink::mojom::AILanguageModelThinkingEffort::kNone);
  auto return_language_model_callback =
      base::BindOnce(&EchoAIManagerImpl::ReturnAILanguageModelCreationResult,
                     weak_ptr_factory_.GetWeakPtr(), std::move(client_remote),
                     std::move(options->sampling_params), enabled_input_types,
                     enabled_output_types, std::move(options->initial_prompts),
                     initial_size, std::move(tools), thinking_effort);

  if (!IsModelDownloadedForCurrentReciever()) {
    // Simulate downloading the model; cache state for the current receiver.
    model_downloaded_receivers_.insert(receivers_.current_receiver());
    content::GetUIThreadTaskRunner()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&EchoAIManagerImpl::DoMockDownloadingAndReturn,
                       weak_ptr_factory_.GetWeakPtr(),
                       std::move(return_language_model_callback)),
        base::Milliseconds(kMockDownloadPreparationTimeMillisecond));
  } else {
    std::move(return_language_model_callback).Run();
  }
}

void EchoAIManagerImpl::CanCreateSummarizer(
    blink::mojom::AISummarizerCreateOptionsPtr options,
    CanCreateSummarizerCallback callback) {
  CanCreateWritingAssistanceClient<blink::mojom::AISummarizerCreateOptionsPtr,
                                   CanCreateSummarizerCallback>(
      std::move(options), std::move(callback));
}

void EchoAIManagerImpl::CreateSummarizer(
    mojo::PendingRemote<blink::mojom::AIManagerCreateSummarizerClient> client,
    blink::mojom::AISummarizerCreateOptionsPtr options,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor) {
  CreateWritingAssistanceClient<blink::mojom::AISummarizerCreateOptionsPtr,
                                blink::mojom::AIManagerCreateSummarizerClient,
                                blink::mojom::AISummarizer, EchoAISummarizer>(
      std::move(client), std::move(options));
}

void EchoAIManagerImpl::GetLanguageModelParams(
    GetLanguageModelParamsCallback callback) {
  std::move(callback).Run(blink::mojom::AILanguageModelParams::New(
      blink::mojom::AILanguageModelSamplingParams::New(
          on_device_model::features::GetOnDeviceModelDefaultTopK(),
          on_device_model::features::GetOnDeviceModelDefaultTemperature()),
      blink::mojom::AILanguageModelSamplingParams::New(
          on_device_model::features::GetOnDeviceModelMaxTopK(),
          /*temperature=*/2.0f)));
}

void EchoAIManagerImpl::CanCreateWriter(
    blink::mojom::AIWriterCreateOptionsPtr options,
    CanCreateWriterCallback callback) {
  CanCreateWritingAssistanceClient<blink::mojom::AIWriterCreateOptionsPtr,
                                   CanCreateWriterCallback>(
      std::move(options), std::move(callback));
}

void EchoAIManagerImpl::CreateWriter(
    mojo::PendingRemote<blink::mojom::AIManagerCreateWriterClient> client,
    blink::mojom::AIWriterCreateOptionsPtr options,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor) {
  CreateWritingAssistanceClient<blink::mojom::AIWriterCreateOptionsPtr,
                                blink::mojom::AIManagerCreateWriterClient,
                                blink::mojom::AIWriter, EchoAIWriter>(
      std::move(client), std::move(options));
}

void EchoAIManagerImpl::CanCreateRewriter(
    blink::mojom::AIRewriterCreateOptionsPtr options,
    CanCreateRewriterCallback callback) {
  CanCreateWritingAssistanceClient<blink::mojom::AIRewriterCreateOptionsPtr,
                                   CanCreateRewriterCallback>(
      std::move(options), std::move(callback));
}

void EchoAIManagerImpl::CreateRewriter(
    mojo::PendingRemote<blink::mojom::AIManagerCreateRewriterClient> client,
    blink::mojom::AIRewriterCreateOptionsPtr options,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor) {
  CreateWritingAssistanceClient<blink::mojom::AIRewriterCreateOptionsPtr,
                                blink::mojom::AIManagerCreateRewriterClient,
                                blink::mojom::AIRewriter, EchoAIRewriter>(
      std::move(client), std::move(options));
}

void EchoAIManagerImpl::CanCreateProofreader(
    blink::mojom::AIProofreaderCreateOptionsPtr options,
    CanCreateProofreaderCallback callback) {
  if (options &&
      !SupportedLanguages(options->expected_input_languages, {},
                          options->correction_explanation_language)) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableUnsupportedLanguage);
    return;
  }
  CanCreateClient<CanCreateProofreaderCallback>(std::move(callback));
}

void EchoAIManagerImpl::CreateProofreader(
    mojo::PendingRemote<blink::mojom::AIManagerCreateProofreaderClient> client,
    blink::mojom::AIProofreaderCreateOptionsPtr options,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor) {
  mojo::Remote<blink::mojom::AIManagerCreateProofreaderClient> client_remote(
      std::move(client));
  if (options &&
      !SupportedLanguages(options->expected_input_languages, {},
                          options->correction_explanation_language)) {
    receivers_.ReportBadMessage("Unsupported language options");
    return;
  }

  CreateClient<blink::mojom::AIManagerCreateProofreaderClient,
               blink::mojom::AIProofreader, EchoAIProofreader>(
      std::move(client_remote));
}

void EchoAIManagerImpl::CanCreateSemanticEmbedder(
    blink::mojom::AISemanticEmbedderCreateOptionsPtr options,
    CanCreateSemanticEmbedderCallback callback) {
  if (options->embedding_space == kEchoUnsupportedEmbeddingSpace) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableUnsupportedEmbeddingSpace);
    return;
  }
  CanCreateClient<CanCreateSemanticEmbedderCallback>(std::move(callback));
}

void EchoAIManagerImpl::CreateSemanticEmbedder(
    mojo::PendingRemote<blink::mojom::AIManagerCreateSemanticEmbedderClient>
        client,
    blink::mojom::AISemanticEmbedderCreateOptionsPtr options,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor) {
  mojo::Remote<blink::mojom::AIManagerCreateSemanticEmbedderClient>
      client_remote(std::move(client));
  if (options->embedding_space == kEchoUnsupportedEmbeddingSpace) {
    receivers_.ReportBadMessage("Unsupported embedding space");
    return;
  }
  if (monitor.is_valid()) {
    download_progress_observers_.Add(std::move(monitor));
  }
  CreateClient<blink::mojom::AIManagerCreateSemanticEmbedderClient,
               blink::mojom::AISemanticEmbedder, EchoAISemanticEmbedder>(
      std::move(client_remote));
}

void EchoAIManagerImpl::GetSupportedEmbeddingSpaces(
    GetSupportedEmbeddingSpacesCallback callback) {
  std::vector<blink::mojom::AISemanticEmbedderSpaceInfoPtr> supported_spaces;
  supported_spaces.push_back(blink::mojom::AISemanticEmbedderSpaceInfo::New(
      kEchoEmbeddingSpace, std::nullopt));
  supported_spaces.push_back(blink::mojom::AISemanticEmbedderSpaceInfo::New(
      kEchoDeprecatedEmbeddingSpace,
      base::Time::FromMillisecondsSinceUnixEpoch(
          kEchoDeprecatedEmbeddingSpaceShutdownMs)));
  std::move(callback).Run(std::move(supported_spaces));
}

void EchoAIManagerImpl::CanCreateDecisionModel(
    blink::mojom::AIDecisionModelCreateOptionsPtr options,
    CanCreateDecisionModelCallback callback) {
  if (options && options->expected_input_languages.has_value() &&
      !IsLanguagesSupported(options->expected_input_languages.value())) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableUnsupportedLanguage);
    return;
  }
  CanCreateClient<CanCreateDecisionModelCallback>(std::move(callback));
}

void EchoAIManagerImpl::CreateDecisionModel(
    mojo::PendingRemote<blink::mojom::AIManagerCreateDecisionModelClient>
        client,
    blink::mojom::AIDecisionModelCreateOptionsPtr options,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor) {
  mojo::Remote<blink::mojom::AIManagerCreateDecisionModelClient> client_remote(
      std::move(client));
  if (!options ||
      (options->expected_input_languages.has_value() &&
       !IsLanguagesSupported(options->expected_input_languages.value()))) {
    client_remote->OnError(
        blink::mojom::AIManagerCreateClientError::kUnableToCreateSession,
        /*quota_error_info=*/nullptr);
    return;
  }
  if (monitor.is_valid()) {
    download_progress_observers_.Add(std::move(monitor));
  }
  RunAfterMockDownload(
      base::BindOnce(&EchoAIManagerImpl::ReturnAIDecisionModelCreationResult,
                     weak_ptr_factory_.GetWeakPtr(), std::move(client_remote),
                     std::move(options->questions)));
}

void EchoAIManagerImpl::ReturnAIDecisionModelCreationResult(
    mojo::Remote<blink::mojom::AIManagerCreateDecisionModelClient>
        client_remote,
    std::vector<blink::mojom::AIDecisionModelQuestionPtr> questions) {
#if !BUILDFLAG(IS_ANDROID)
  mojo::PendingRemote<blink::mojom::AIDecisionModel> pending_remote;
  mojo::MakeSelfOwnedReceiver(
      std::make_unique<EchoAIDecisionModel>(std::move(questions)),
      pending_remote.InitWithNewPipeAndPassReceiver());
  client_remote->OnSessionCreated(std::move(pending_remote));
#else
  client_remote->OnError(
      blink::mojom::AIManagerCreateClientError::kUnableToCreateSession,
      /*quota_error_info=*/nullptr);
#endif
}

template <typename CanCreateCallback>
void EchoAIManagerImpl::CanCreateClient(CanCreateCallback callback) {
  std::move(callback).Run(
      IsModelDownloadedForCurrentReciever()
          ? blink::mojom::ModelAvailabilityCheckResult::kAvailable
          : blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
}

template <typename AIClientRemote,
          typename AIPendingRemote,
          typename EchoAIClient>
void EchoAIManagerImpl::CreateClient(
    mojo::Remote<AIClientRemote> client_remote) {
  RunAfterMockDownload(
      base::BindOnce(&EchoAIManagerImpl::ReturnAIClientCreationResult<
                         AIClientRemote, AIPendingRemote, EchoAIClient>,
                     weak_ptr_factory_.GetWeakPtr(), std::move(client_remote)));
}

void EchoAIManagerImpl::RunAfterMockDownload(base::OnceClosure return_task) {
  if (!IsModelDownloadedForCurrentReciever()) {
    // Simulate downloading the model; cache state for the current receiver.
    model_downloaded_receivers_.insert(receivers_.current_receiver());
    content::GetUIThreadTaskRunner()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&EchoAIManagerImpl::DoMockDownloadingAndReturn,
                       weak_ptr_factory_.GetWeakPtr(), std::move(return_task)),
        base::Milliseconds(kMockDownloadPreparationTimeMillisecond));
  } else {
    std::move(return_task).Run();
  }
}

template <typename AICreateOptions, typename CanCreateCallback>
void EchoAIManagerImpl::CanCreateWritingAssistanceClient(
    AICreateOptions options,
    CanCreateCallback callback) {
  if (options && !SupportedLanguages(options->expected_input_languages,
                                     options->expected_context_languages,
                                     options->output_language)) {
    std::move(callback).Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableUnsupportedLanguage);
    return;
  }
  CanCreateClient<CanCreateCallback>(std::move(callback));
}

template <typename AICreateOptions,
          typename AIClientRemote,
          typename AIPendingRemote,
          typename EchoAIClient>
void EchoAIManagerImpl::CreateWritingAssistanceClient(
    mojo::PendingRemote<AIClientRemote> client,
    AICreateOptions options) {
  mojo::Remote<AIClientRemote> client_remote(std::move(client));
  if (options && !SupportedLanguages(options->expected_input_languages,
                                     options->expected_context_languages,
                                     options->output_language)) {
    receivers_.ReportBadMessage("Unsupported language options");
    return;
  }

  const size_t context_usage =
      options && options->shared_context ? options->shared_context->size() : 0;
  if (context_usage > kMaxContextSizeInTokens) {
    client_remote->OnError(
        blink::mojom::AIManagerCreateClientError::kInitialInputTooLarge,
        blink::mojom::QuotaErrorInfo::New(context_usage,
                                          kMaxContextSizeInTokens));
    return;
  }

  RunAfterMockDownload(base::BindOnce(
      &EchoAIManagerImpl::ReturnAIWritingAssistanceClientCreationResult<
          AIClientRemote, AIPendingRemote, EchoAIClient>,
      weak_ptr_factory_.GetWeakPtr(), std::move(client_remote),
      static_cast<uint32_t>(context_usage)));
}

template <typename AIClientRemote,
          typename AIPendingRemote,
          typename EchoAIClient>
void EchoAIManagerImpl::ReturnAIClientCreationResult(
    mojo::Remote<AIClientRemote> client_remote) {
  mojo::PendingRemote<AIPendingRemote> pending_remote;
  mojo::MakeSelfOwnedReceiver(std::make_unique<EchoAIClient>(),
                              pending_remote.InitWithNewPipeAndPassReceiver());
  if constexpr (std::is_same_v<AIPendingRemote,
                               blink::mojom::AISemanticEmbedder>) {
    client_remote->OnResult(
        std::move(pending_remote),
        blink::mojom::AISemanticEmbedderInfo::New(kMaxContextSizeInTokens));
  } else {
    client_remote->OnResult(std::move(pending_remote), kMaxContextSizeInTokens,
                            /*context_usage=*/0);
  }
}

template <typename AIClientRemote,
          typename AIPendingRemote,
          typename EchoAIClient>
void EchoAIManagerImpl::ReturnAIWritingAssistanceClientCreationResult(
    mojo::Remote<AIClientRemote> client_remote,
    uint32_t context_usage) {
  mojo::PendingRemote<AIPendingRemote> pending_remote;
  mojo::MakeSelfOwnedReceiver(std::make_unique<EchoAIClient>(context_usage),
                              pending_remote.InitWithNewPipeAndPassReceiver());
  client_remote->OnResult(std::move(pending_remote), kMaxContextSizeInTokens,
                          context_usage);
}

void EchoAIManagerImpl::ReturnAILanguageModelCreationResult(
    mojo::Remote<blink::mojom::AIManagerCreateLanguageModelClient>
        client_remote,
    blink::mojom::AILanguageModelSamplingParamsPtr sampling_params,
    base::flat_set<blink::mojom::AILanguageModelPromptType> enabled_input_types,
    base::flat_set<blink::mojom::AILanguageModelPromptType>
        enabled_output_types,
    std::vector<blink::mojom::AILanguageModelPromptPtr> initial_prompts,
    uint32_t initial_context_usage,
    std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools,
    blink::mojom::AILanguageModelThinkingEffort thinking_effort) {
  mojo::PendingRemote<blink::mojom::AILanguageModel> language_model;
  auto model_sampling_params =
      sampling_params
          ? std::move(sampling_params)
          : blink::mojom::AILanguageModelSamplingParams::New(
                on_device_model::features::GetOnDeviceModelDefaultTopK(),
                on_device_model::features::
                    GetOnDeviceModelDefaultTemperature());

  mojo::MakeSelfOwnedReceiver(
      std::make_unique<EchoAILanguageModel>(
          model_sampling_params->Clone(), enabled_input_types,
          enabled_output_types, std::move(initial_prompts),
          initial_context_usage, std::move(tools), thinking_effort),
      language_model.InitWithNewPipeAndPassReceiver());
  client_remote->OnResult(
      std::move(language_model),
      blink::mojom::AILanguageModelInstanceInfo::New(
          kMaxContextSizeInTokens, initial_context_usage,
          std::move(model_sampling_params),
          std::vector<blink::mojom::AILanguageModelPromptType>(
              enabled_input_types.begin(), enabled_input_types.end()),
          std::vector<blink::mojom::AILanguageModelPromptType>(
              enabled_output_types.begin(), enabled_output_types.end()),
          /*audio_sample_rate_hz=*/std::nullopt,
          /*audio_channel_count=*/std::nullopt,
          /*sampling_mode=*/std::nullopt, thinking_effort));
}

void EchoAIManagerImpl::DoMockDownloadingAndReturn(base::OnceClosure callback) {
  // Mock the downloading process update for testing.
  for (auto& observer : download_progress_observers_) {
    observer->OnDownloadProgressUpdate(0, kMockModelSizeBytes);
    observer->OnDownloadProgressUpdate(kMockModelSizeBytes / 3,
                                       kMockModelSizeBytes);
    observer->OnDownloadProgressUpdate(kMockModelSizeBytes / 3 * 2,
                                       kMockModelSizeBytes);
    observer->OnDownloadProgressUpdate(kMockModelSizeBytes,
                                       kMockModelSizeBytes);
  }

  // We use a small delay here to mitigate a Mojo IPC race condition.
  // The progress events are fired over the download_progress_observers_ Mojo
  // pipe, while the creation callback resolves over a separate client Mojo
  // pipe. The delay mitigates flakiness but doesn't strictly guarantee
  // ordering.
  // TODO: Use a more robust synchronization method.
  content::GetUIThreadTaskRunner()->PostDelayedTask(
      FROM_HERE, std::move(callback), base::Milliseconds(10));
}

bool EchoAIManagerImpl::IsModelDownloadedForCurrentReciever() const {
  return model_downloaded_receivers_.contains(receivers_.current_receiver());
}

}  // namespace content
