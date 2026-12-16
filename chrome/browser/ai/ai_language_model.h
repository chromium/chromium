// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AI_AI_LANGUAGE_MODEL_H_
#define CHROME_BROWSER_AI_AI_LANGUAGE_MODEL_H_

#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>

#include "base/containers/flat_set.h"
#include "base/containers/queue.h"
#include "base/containers/span.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/types/expected.h"
#include "chrome/browser/ai/ai_context_bound_object.h"
#include "chrome/browser/ai/ai_context_bound_object_set.h"
#include "components/on_device_ai/ai_utils.h"
#include "components/optimization_guide/core/model_execution/model_broker_client.h"
#include "components/optimization_guide/core/model_execution/on_device_capability.h"
#include "components/optimization_guide/core/optimization_guide_logger.h"
#include "components/optimization_guide/proto/features/prompt_api.pb.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "services/on_device_model/public/mojom/on_device_model.mojom.h"
#include "third_party/blink/public/mojom/ai/ai_common.mojom-forward.h"
#include "third_party/blink/public/mojom/ai/ai_language_model.mojom.h"
#include "third_party/blink/public/mojom/ai/ai_manager.mojom-forward.h"
#include "third_party/blink/public/mojom/ai/model_streaming_responder.mojom.h"

// The implementation of `blink::mojom::AILanguageModel`, which exposes the APIs
// for model execution.
class AILanguageModel : public AIContextBoundObject,
                        public blink::mojom::AILanguageModel,
                        public on_device_model::mojom::ContextClient {
 public:
  using PromptApiMetadata = optimization_guide::proto::PromptApiMetadata;

  // The minimum version of the model execution config for prompt API that
  // starts using proto instead of string value for the request.
  static constexpr uint32_t kMinVersionUsingProto = 2;

  // Outcome of the repetition guard for an unconstrained prompt generation.
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(AILanguageModelRepetitionGuardOutcome)
  enum class RepetitionGuardOutcome {
    kNoRepeats = 0,
    kRepeatsCompleted = 1,
    kRepeatsTruncated = 2,
    kHalted = 3,
    kMaxValue = kHalted,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/ai/enums.xml:AILanguageModelRepetitionGuardOutcome)

  // The Context class manages the history of prompt input and output. Context
  // is stored in a FIFO and kept below a limited number of tokens when overflow
  // occurs.
  class Context {
   public:
    // A piece of the prompt history and it's size.
    struct ContextItem {
      ContextItem();
      ContextItem(const ContextItem&);
      ContextItem(ContextItem&&);
      ~ContextItem();

      on_device_model::mojom::InputPtr input;
      uint32_t tokens = 0;
      bool is_generated = false;
    };

    explicit Context(uint32_t total_model_tokens);
    Context(const Context&);
    ~Context();

    // The status of the result returned from `ReserveSpace()`.
    enum class SpaceReservationResult {
      // There remaining space is enough for the required tokens.
      kSufficientSpace = 0,
      // There remaining space is not enough for the required tokens, but after
      // evicting some of the oldest `ContextItem`s, it has enough space now.
      kSpaceMadeAvailable,
      // Even after evicting all the `ContextItem`s, it's not possible to make
      // enough space. In this case, no eviction will happen.
      kInsufficientSpace
    };

    // Make sure the context has at least `number_of_tokens` available, if there
    // is no enough space, the oldest `ContextItem`s will be evicted.
    SpaceReservationResult ReserveSpace(uint32_t num_tokens);

    // Insert a new context item, this may evict some oldest items to ensure the
    // total number of tokens in the context is below the limit. It returns the
    // result from the space reservation.
    SpaceReservationResult AddContextItem(ContextItem context_item);

    // Returns an input containing all of the current prompt history excluding
    // the initial prompts. This does not include prompts removed due to
    // overflow handling.
    on_device_model::mojom::InputPtr GetNonInitialPrompts();

    // Returns the number of tokens that can be evicted from the context. This
    // is calculated as the total number of tokens the model can hold minus the
    // number of tokens used by the initial prompts.
    uint32_t GetEvictableTokensCapacity() const {
      return total_model_tokens_ > non_evictable_tokens_
                 ? total_model_tokens_ - non_evictable_tokens_
                 : 0;
    }
    // Returns the number of tokens that can be added to the evictable context.
    uint32_t GetAvailableTokens() const {
      const uint32_t used = current_tokens();
      return total_model_tokens_ > used ? total_model_tokens_ - used : 0;
    }

    // Returns the total number of tokens currently in the context.
    uint32_t current_tokens() const {
      return non_evictable_tokens_ + evictable_tokens_;
    }
    // Returns the number of tokens currently in the evictable context.
    uint32_t evictable_tokens() const { return evictable_tokens_; }
    // Returns the number of tokens used by the initial prompts.
    uint32_t non_evictable_tokens() const { return non_evictable_tokens_; }
    void set_non_evictable_tokens(uint32_t non_evictable_tokens) {
      non_evictable_tokens_ = non_evictable_tokens;
    }
    const std::deque<ContextItem>& context_items() const {
      return context_items_;
    }

   private:
    // The total number of tokens that the model can hold.
    uint32_t total_model_tokens_;
    // Number of tokens currently in the evictable context.
    uint32_t evictable_tokens_ = 0;
    // Number of tokens used by the non-evictable initial prompts.
    uint32_t non_evictable_tokens_ = 0;
    std::deque<ContextItem> context_items_;
  };

  AILanguageModel(AIContextBoundObjectSet& context_bound_object_set,
                  on_device_model::mojom::SessionParamsPtr session_params,
                  base::WeakPtr<optimization_guide::ModelClient> model_client,
                  mojo::PendingRemote<on_device_model::mojom::Session> session,
                  base::WeakPtr<OptimizationGuideLogger> logger);
  AILanguageModel(const AILanguageModel&) = delete;
  AILanguageModel& operator=(const AILanguageModel&) = delete;

  ~AILanguageModel() override;

  // Returns the metadata parsed to the `PromptApiMetadata` from `any`.
  static PromptApiMetadata ParseMetadata(
      const optimization_guide::proto::Any& any);

  // Returns a set of BCP 47 base language codes that are supported and enabled,
  // or nullopt if all languages are enabled (e.g. via local flags).
  static std::optional<base::flat_set<std::string>>
  GetEnabledLanguageBaseCodes();
  // Returns a set of BCP 47 base language codes that are supported by default.
  static base::flat_set<std::string> GetDefaultSupportedLanguageBaseCodes();

  // Returns a bad-message reason if any prompt contains a tool call outside the
  // assistant role or a tool response outside the user role.
  static std::optional<std::string_view> GetInvalidToolRoleError(
      const std::vector<blink::mojom::AILanguageModelPromptPtr>& prompts);

  // Returns an error message if any tool declaration violates Prompt API or
  // on-device model tool limits.
  static std::optional<std::string> GetInvalidToolsError(
      base::span<const blink::mojom::AILanguageModelToolDeclarationPtr> tools);

  // Format the initial prompts, gets the token count, updates the session,
  // and reports to `create_client`. `thinking_effort` is the default for
  // prompts, and `include_thoughts` controls whether thoughts are streamed.
  void Initialize(
      std::vector<blink::mojom::AILanguageModelPromptPtr> initial_prompts,
      std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools,
      blink::mojom::AILanguageModelThinkingEffort thinking_effort,
      bool include_thoughts,
      mojo::PendingRemote<blink::mojom::AIManagerCreateLanguageModelClient>
          create_client);

  // `blink::mojom::AILanguageModel` implementation.
  void Prompt(std::vector<blink::mojom::AILanguageModelPromptPtr> prompts,
              on_device_model::mojom::ResponseConstraintPtr constraint,
              std::optional<blink::mojom::AILanguageModelThinkingEffort>
                  thinking_effort,
              mojo::PendingRemote<blink::mojom::ModelStreamingResponder>
                  pending_responder) override;
  void Append(std::vector<blink::mojom::AILanguageModelPromptPtr> prompts,
              mojo::PendingRemote<blink::mojom::ModelStreamingResponder>
                  pending_responder) override;
  void Fork(
      mojo::PendingRemote<blink::mojom::AIManagerCreateLanguageModelClient>
          client) override;
  void Destroy() override;
  void MeasureInputUsage(
      std::vector<blink::mojom::AILanguageModelPromptPtr> prompts,
      MeasureInputUsageCallback callback) override;

  // AIContextBoundObject:
  void SetPriority(on_device_model::mojom::Priority priority) override;

  // on_device_model::mojom::ContextClient:
  void OnComplete(uint32_t tokens_processed,
                  std::optional<base::TimeDelta> execution_duration) override;

  blink::mojom::AILanguageModelInstanceInfoPtr GetLanguageModelInstanceInfo();

  // Returns the total number of tokens that the model can hold.
  uint32_t GetTotalModelTokens() const;

 private:
  mojo::PendingRemote<blink::mojom::AILanguageModel> BindRemote();

  class PromptState;
  void InitializeGetInputSizeComplete(
      on_device_model::mojom::InputPtr input,
      mojo::PendingRemote<blink::mojom::AIManagerCreateLanguageModelClient>
          create_client,
      std::optional<uint32_t> token_count);

  void ForkInternal(
      mojo::PendingRemote<blink::mojom::AIManagerCreateLanguageModelClient>
          client,
      base::OnceClosure on_complete);

  void PromptInternal(
      std::vector<blink::mojom::AILanguageModelPromptPtr> prompts,
      on_device_model::mojom::ResponseConstraintPtr constraint,
      std::optional<blink::mojom::AILanguageModelThinkingEffort>
          thinking_effort,
      mojo::PendingRemote<blink::mojom::ModelStreamingResponder>
          pending_responder,
      base::OnceClosure on_complete);
  void PromptGetInputSizeComplete(base::OnceClosure on_complete,
                                  std::optional<uint32_t> result);
  void OnPromptOutputComplete();

  // Called if the create client disconnects while appending initial prompts.
  void OnCreateClientDisconnected();
  // Called if the receiver for initial prompt appending is disconnected.
  void OnInitialAppendDisconnected();

  void AppendInternal(
      std::vector<blink::mojom::AILanguageModelPromptPtr> prompts,
      mojo::PendingRemote<blink::mojom::ModelStreamingResponder>
          pending_responder,
      base::OnceClosure on_complete);

  void HandleOverflow();
  void GetSizeInTokens(
      on_device_model::mojom::InputPtr input,
      base::OnceCallback<void(std::optional<uint32_t>)> callback);
  void EnsureSessionConnected();

  // These methods are used for implementing queueing.
  using QueueCallback = base::OnceCallback<void(base::OnceClosure)>;
  void AddToQueue(QueueCallback task);
  void TaskComplete();
  void RunNext();

  // Contains just the initial prompts. This should not change throughout the
  // lifetime of this object. If this object is valid, `current_session_` can
  // also be assumed to be valid, as any disconnects should apply to both
  // remotes (e.g. a service crash).
  mojo::Remote<on_device_model::mojom::Session> initial_session_;
  on_device_model::mojom::InputPtr initial_input_;
  // Names of tools declared for this session.
  base::flat_set<std::string> declared_tool_names_;
  // The default thinking effort for prompts in this session.
  blink::mojom::AILanguageModelThinkingEffort thinking_effort_ =
      blink::mojom::AILanguageModelThinkingEffort::kNone;
  // Whether thoughts are streamed to the client. This is fixed for the session
  // by whether its expected outputs include thoughts.
  bool include_thoughts_ = false;

  // Contains the current committed session state. This will be replaced after a
  // successful prompt with the latest session state.
  mojo::Remote<on_device_model::mojom::Session> current_session_;

  // The session params the initial session was created with.
  on_device_model::mojom::SessionParamsPtr session_params_;

  // Holds all the input and output from the previous prompt.
  std::unique_ptr<Context> context_;
  // It's safe to store `raw_ref` here since both `this` and `ai_manager_` are
  // owned by `context_bound_object_set_`, and they will be destroyed together.
  base::raw_ref<AIContextBoundObjectSet> context_bound_object_set_;

  // Holds the queue of operations to be run.
  base::queue<QueueCallback> queue_;
  // Whether a task is currently running.
  bool task_running_ = false;

  base::WeakPtr<optimization_guide::ModelClient> model_client_;

  // Holds state for any currently active prompt.
  std::unique_ptr<PromptState> prompt_state_;

  base::WeakPtr<OptimizationGuideLogger> logger_;

  mojo::Receiver<blink::mojom::AILanguageModel> receiver_{this};

  // Held while processing initial prompts, before resolving session creation.
  mojo::Remote<blink::mojom::AIManagerCreateLanguageModelClient> create_client_;
  // Handles results from appending initial prompts to the session.
  mojo::Receiver<on_device_model::mojom::ContextClient>
      initial_append_receiver_{this};

  base::WeakPtrFactory<AILanguageModel> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_AI_AI_LANGUAGE_MODEL_H_
