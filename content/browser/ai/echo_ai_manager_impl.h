// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_AI_ECHO_AI_MANAGER_IMPL_H_
#define CONTENT_BROWSER_AI_ECHO_AI_MANAGER_IMPL_H_

#include <variant>

#include "base/containers/flat_set.h"
#include "base/no_destructor.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/render_frame_host.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/remote_set.h"
#include "services/on_device_model/public/mojom/download_observer.mojom.h"
#include "third_party/blink/public/mojom/ai/ai_decision_model.mojom.h"
#include "third_party/blink/public/mojom/ai/ai_language_model.mojom.h"
#include "third_party/blink/public/mojom/ai/ai_manager.mojom.h"

namespace content {

// The implementation of `blink::mojom::AIManager` that creates session which
// only echoes back the prompt text used for testing, and all the parameters
// will be set using the default value.
class EchoAIManagerImpl : public blink::mojom::AIManager {
 public:
  // The context size for EchoAIManagerImpl is intentionally set to a small
  // value so we can easily simulate the context overflow scenario.
  static constexpr int kMaxContextSizeInTokens = 1000;

  EchoAIManagerImpl(const EchoAIManagerImpl&) = delete;
  EchoAIManagerImpl& operator=(const EchoAIManagerImpl&) = delete;

  ~EchoAIManagerImpl() override;

  static void Create(mojo::PendingReceiver<blink::mojom::AIManager> receiver);

 private:
  friend base::NoDestructor<EchoAIManagerImpl>;

  EchoAIManagerImpl();

  // `blink::mojom::AIManager` implementation.
  void CanCreateLanguageModel(
      blink::mojom::AILanguageModelCreateOptionsPtr options,
      CanCreateLanguageModelCallback callback) override;
  void CreateLanguageModel(
      mojo::PendingRemote<blink::mojom::AIManagerCreateLanguageModelClient>
          client,
      blink::mojom::AILanguageModelCreateOptionsPtr options,
      mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor)
      override;
  void CanCreateSummarizer(blink::mojom::AISummarizerCreateOptionsPtr options,
                           CanCreateSummarizerCallback callback) override;
  void CreateSummarizer(
      mojo::PendingRemote<blink::mojom::AIManagerCreateSummarizerClient> client,
      blink::mojom::AISummarizerCreateOptionsPtr options,
      mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor)
      override;
  void GetLanguageModelParams(GetLanguageModelParamsCallback callback) override;
  void CanCreateWriter(blink::mojom::AIWriterCreateOptionsPtr options,
                       CanCreateWriterCallback callback) override;
  void CreateWriter(
      mojo::PendingRemote<blink::mojom::AIManagerCreateWriterClient> client,
      blink::mojom::AIWriterCreateOptionsPtr options,
      mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor)
      override;
  void CanCreateRewriter(blink::mojom::AIRewriterCreateOptionsPtr options,
                         CanCreateRewriterCallback callback) override;
  void CreateRewriter(
      mojo::PendingRemote<blink::mojom::AIManagerCreateRewriterClient> client,
      blink::mojom::AIRewriterCreateOptionsPtr options,
      mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor)
      override;
  void CanCreateProofreader(blink::mojom::AIProofreaderCreateOptionsPtr options,
                            CanCreateProofreaderCallback callback) override;
  void CreateProofreader(
      mojo::PendingRemote<blink::mojom::AIManagerCreateProofreaderClient>
          client,
      blink::mojom::AIProofreaderCreateOptionsPtr options,
      mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor)
      override;
  void CanCreateSemanticEmbedder(
      blink::mojom::AISemanticEmbedderCreateOptionsPtr options,
      CanCreateSemanticEmbedderCallback callback) override;
  void CreateSemanticEmbedder(
      mojo::PendingRemote<blink::mojom::AIManagerCreateSemanticEmbedderClient>
          client,
      blink::mojom::AISemanticEmbedderCreateOptionsPtr options,
      mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor)
      override;
  void GetSupportedEmbeddingSpaces(
      GetSupportedEmbeddingSpacesCallback callback) override;
  void CanCreateDecisionModel(
      blink::mojom::AIDecisionModelCreateOptionsPtr options,
      CanCreateDecisionModelCallback callback) override;
  void CreateDecisionModel(
      mojo::PendingRemote<blink::mojom::AIManagerCreateDecisionModelClient>
          client,
      blink::mojom::AIDecisionModelCreateOptionsPtr options,
      mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor)
      override;

  template <typename CanCreateCallback>
  void CanCreateClient(CanCreateCallback callback);

  template <typename AIClientRemote,
            typename AIPendingRemote,
            typename EchoAIClient>
  void CreateClient(mojo::Remote<AIClientRemote> client_remote);

  template <typename AICreateOptions, typename CanCreateCallback>
  void CanCreateWritingAssistanceClient(AICreateOptions options,
                                        CanCreateCallback callback);

  template <typename AICreateOptions,
            typename AIClientRemote,
            typename AIPendingRemote,
            typename EchoAIClient>
  void CreateWritingAssistanceClient(mojo::PendingRemote<AIClientRemote> client,
                                     AICreateOptions options);

  template <typename AIClientRemote,
            typename AIPendingRemote,
            typename EchoAIClient>
  void ReturnAIClientCreationResult(mojo::Remote<AIClientRemote> client_remote);

  template <typename AIClientRemote,
            typename AIPendingRemote,
            typename EchoAIClient>
  void ReturnAIWritingAssistanceClientCreationResult(
      mojo::Remote<AIClientRemote> client_remote,
      uint32_t context_usage);

  void ReturnAIDecisionModelCreationResult(
      mojo::Remote<blink::mojom::AIManagerCreateDecisionModelClient>
          client_remote,
      std::vector<blink::mojom::AIDecisionModelQuestionPtr> questions);

  void ReturnAILanguageModelCreationResult(
      mojo::Remote<blink::mojom::AIManagerCreateLanguageModelClient>
          client_remote,
      blink::mojom::AILanguageModelSamplingParamsPtr sampling_params,
      base::flat_set<blink::mojom::AILanguageModelPromptType>
          enabled_input_types,
      base::flat_set<blink::mojom::AILanguageModelPromptType>
          enabled_output_types,
      std::vector<blink::mojom::AILanguageModelPromptPtr> initial_prompts,
      uint32_t initial_context_usage,
      std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools,
      blink::mojom::AILanguageModelThinkingEffort thinking_effort);

  void RunAfterMockDownload(base::OnceClosure return_task);
  void DoMockDownloadingAndReturn(base::OnceClosure callback);

  // Returns whether the current mojo receiver triggered mock model download.
  bool IsModelDownloadedForCurrentReciever() const;

  // The set of mojo receivers that have triggered mock model download.
  base::flat_set<mojo::ReceiverId> model_downloaded_receivers_;

  mojo::RemoteSet<on_device_model::mojom::DownloadObserver>
      download_progress_observers_;

  mojo::ReceiverSet<blink::mojom::AIManager> receivers_;

  base::WeakPtrFactory<EchoAIManagerImpl> weak_ptr_factory_{this};
};

}  // namespace content

#endif  // CONTENT_BROWSER_AI_ECHO_AI_MANAGER_IMPL_H_
