// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_ON_DEVICE_MODEL_ANDROID_BACKEND_SESSION_IMPL_ANDROID_H_
#define SERVICES_ON_DEVICE_MODEL_ANDROID_BACKEND_SESSION_IMPL_ANDROID_H_

#include <optional>
#include <string>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "components/optimization_guide/proto/model_execution.pb.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/on_device_model/android/jni_headers/AiCoreSessionWrapper_shared_jni.h"
#include "services/on_device_model/android/sequence_checker_helper.h"
#include "services/on_device_model/backend_session.h"
#include "third_party/jni_zero/jni_zero.h"

namespace on_device_model {

// Android implementation of BackendSession. A Java counterpart with the same
// lifetime will be created when this object is created. The model may be loaded
// in memory as soon as this object is created.
class BackendSessionImplAndroid : public BackendSession {
 public:
  // The result of a generate call.
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // GENERATED_JAVA_ENUM_PACKAGE: org.chromium.on_device_model
  enum class GenerateResult {
    kSuccess = 0,
    kUnknownError = 1,
    // The backend API is not constructed. This happens if this is an upstream
    // build.
    kApiNotAvailable = 2,
    // The backend is not able to find the feature ID. This can happen if AICore
    // doesn't enable the feature as part of experiments or device filters.
    kFeatureIsNull = 3,
    // An exception is thrown when getting the feature. This can happen if the
    // AICore APK is not installed on the device.
    kGetFeatureError = 4,
    // A general exception is thrown when running inference.
    kInferenceGeneralError = 5,
    // A request processing error is thrown when running inference. This may
    // be caused by safety filtering.
    kInferenceRequestProcessingError = 6,
    // A response processing error is thrown when running inference. This may
    // be caused by safety filtering.
    kInferenceResponseProcessingError = 7,
    // An invalid argument error when building the inference request. This can
    // happen when request parameters violate MLKit API constraints (e.g.,
    // maxOutputTokens cannot exceed 256).
    kInvalidRequestArgumentError = 8,
    kMaxValue = kInvalidRequestArgumentError,
  };

  BackendSessionImplAndroid(
      optimization_guide::proto::ModelExecutionFeature feature,
      on_device_model::mojom::SessionParamsPtr params);
  ~BackendSessionImplAndroid() override;

  // BackendSession:
  void Append(on_device_model::mojom::AppendOptionsPtr options,
              mojo::PendingRemote<on_device_model::mojom::ContextClient> client,
              mojo::ReportBadMessageCallback bad_message_callback,
              base::OnceClosure on_complete) override;
  void Generate(
      on_device_model::mojom::GenerateOptionsPtr input,
      mojo::PendingRemote<on_device_model::mojom::StreamingResponder> response,
      base::OnceCallback<void(bool session_invalidated)> on_complete) override;
  void SizeInTokens(on_device_model::mojom::InputPtr input,
                    mojo::ReportBadMessageCallback bad_message_callback,
                    base::OnceCallback<void(uint32_t)> callback) override;
  void Score(const std::string& text,
             base::OnceCallback<void(float)> callback) override;
  void ScoreTokens(
      std::vector<std::string> texts,
      base::OnceCallback<void(const std::optional<std::vector<float>>&)>
          callback) override;
  void GetProbabilitiesBlocking(
      const std::string& input,
      base::OnceCallback<void(const std::vector<float>&)> callback) override;
  std::unique_ptr<BackendSession> Clone() override;
  void AsrStream(on_device_model::mojom::AsrStreamOptionsPtr options,
                 mojo::PendingRemote<on_device_model::mojom::AsrStreamResponder>
                     response) override;
  void AsrAddAudioChunk(on_device_model::mojom::AudioDataPtr data) override;
  void AsrEndStream() override;
  void Hint(on_device_model::mojom::HintOptionsPtr options) override;

  // Called by Java (can be called on any thread):
  // Called when the response of `Generate` is received from the AiCoreSession.
  void OnResponse(const std::string& response);
  // Called when the response of `Generate` is completed from the AiCoreSession.
  void OnComplete(GenerateResult generate_result);
  // Called when the result of `GetSizeInTokens` is received from the
  // AiCoreSession.
  void OnSizeInTokensResult(uint32_t size);

  const std::string& GetBufferedResponseForTesting() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return response_text_;
  }

 private:
  BackendSessionImplAndroid(
      optimization_guide::proto::ModelExecutionFeature feature,
      on_device_model::mojom::SessionParamsPtr params,
      std::vector<on_device_model::mojom::InputPiecePtr> context_input_pieces);

  void OnAppendSizeInTokensResult(
      on_device_model::mojom::InputPtr input,
      mojo::Remote<on_device_model::mojom::ContextClient> client,
      base::OnceClosure on_complete,
      uint32_t tokens_processed);
  void OnResponseOnSequence(const std::string& response);
  void OnCompleteOnSequence(GenerateResult generate_result);
  void FinishGenerate(bool succeeded, uint32_t output_token_count);
  void OnSizeInTokensResultOnSequence(uint32_t size);

  // The Java counterpart of this object.
  jni_zero::ScopedJavaGlobalRef<JAiCoreSessionWrapper> java_session_;

  // The responder to use for the current `Generate` call. Only storing one
  // responder is fine because `Generate` is only called until the previous one
  // completes.
  mojo::Remote<on_device_model::mojom::StreamingResponder> responder_;

  // State for the current `Generate` call.
  std::string response_text_;
  base::OnceCallback<void(bool session_invalidated)> generate_on_complete_;

  // Callback for the current GetSizeInTokens call.
  base::OnceCallback<void(uint32_t)> size_in_tokens_callback_;

  // The accumulated context of the current session.
  std::vector<on_device_model::mojom::InputPiecePtr> context_input_pieces_;

  // The feature for which this session was created.
  const optimization_guide::proto::ModelExecutionFeature feature_;

  // The params used to create this session.
  on_device_model::mojom::SessionParamsPtr params_;

  SEQUENCE_CHECKER(sequence_checker_);
  SequenceCheckerHelper sequence_checker_helper_;

  // The weak pointer created on the main sequence.
  base::WeakPtr<BackendSessionImplAndroid> weak_ptr_;
  base::WeakPtrFactory<BackendSessionImplAndroid> weak_factory_{this};
};

}  // namespace on_device_model

#endif  // SERVICES_ON_DEVICE_MODEL_ANDROID_BACKEND_SESSION_IMPL_ANDROID_H_
