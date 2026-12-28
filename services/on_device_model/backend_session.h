// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_ON_DEVICE_MODEL_BACKEND_SESSION_H_
#define SERVICES_ON_DEVICE_MODEL_BACKEND_SESSION_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/component_export.h"
#include "base/functional/callback_forward.h"
#include "mojo/public/cpp/bindings/message.h"
#include "services/on_device_model/public/mojom/on_device_model.mojom.h"

namespace on_device_model {

// An interface for a session that can be implemented by different backends.
class COMPONENT_EXPORT(ON_DEVICE_MODEL) BackendSession {
 public:
  virtual ~BackendSession() = default;

  // Appends input to a session. Calls `on_complete` when the append operation
  // has completed.
  virtual void Append(
      on_device_model::mojom::AppendOptionsPtr options,
      mojo::PendingRemote<on_device_model::mojom::ContextClient> client,
      mojo::ReportBadMessageCallback bad_message_callback,
      base::OnceClosure on_complete) = 0;

  // Generates output for this session, appending generated tokens to the
  // session's context in place. Calls `on_complete` when generation finishes,
  // fails, or is cancelled; `session_invalidated` is true if an in-flight
  // generation failed or was cancelled (leaving the session in an unspecified
  // state so the caller should close it), and false on success or when the
  // backend session remains valid. Must only be true when
  // `StreamingResponder::OnComplete()` was not called. `on_complete` may delete
  // `this`.
  virtual void Generate(
      on_device_model::mojom::GenerateOptionsPtr input,
      mojo::PendingRemote<on_device_model::mojom::StreamingResponder> response,
      base::OnceCallback<void(bool session_invalidated)> on_complete) = 0;

  // Calls `callback` for the size of `input` in tokens.
  virtual void SizeInTokens(on_device_model::mojom::InputPtr input,
                            mojo::ReportBadMessageCallback bad_message_callback,
                            base::OnceCallback<void(uint32_t)> callback) = 0;

  // Gets the probability score of the first token in `text` on top of the
  // current context.
  virtual void Score(const std::string& text,
                     base::OnceCallback<void(float)> callback) = 0;

  // Gets the probability score of the first token in each entry of `texts` on
  // top of the current context without modifying this session's context.
  // `texts` must be non-empty, and the caller must not mutate this session
  // until `callback` runs. Returns one probability per entry in the same
  // order as `texts`, or `std::nullopt` on failure.
  virtual void ScoreTokens(
      std::vector<std::string> texts,
      base::OnceCallback<void(const std::optional<std::vector<float>>&)>
          callback) = 0;

  // Gets the probability for a series of tokens on top of the current
  // context.
  virtual void GetProbabilitiesBlocking(
      const std::string& input,
      base::OnceCallback<void(const std::vector<float>&)> callback) = 0;

  // Clones the current session. The cloned session will have the same context
  // as the current session.
  virtual std::unique_ptr<BackendSession> Clone() = 0;

  // Start a new Automatic Speech Recognition transcription stream.
  virtual void AsrStream(
      on_device_model::mojom::AsrStreamOptionsPtr options,
      mojo::PendingRemote<on_device_model::mojom::AsrStreamResponder>
          responder) = 0;

  // Add a chunk of audio the ASR stream.
  virtual void AsrAddAudioChunk(mojom::AudioDataPtr data) = 0;

  // Ends the current ASR stream, flushing remaining audio and sending final
  // results followed by `OnComplete()` to the stream's `AsrStreamResponder`.
  virtual void AsrEndStream() = 0;

  // Provides hints about future requests.
  virtual void Hint(mojom::HintOptionsPtr options) = 0;
};

}  // namespace on_device_model

#endif  // SERVICES_ON_DEVICE_MODEL_BACKEND_SESSION_H_
