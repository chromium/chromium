// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/on_device_context.h"

#include "base/functional/bind.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/to_string.h"
#include "base/types/expected.h"
#include "components/optimization_guide/core/model_execution/multimodal_message.h"
#include "components/optimization_guide/core/model_execution/on_device_capability.h"
#include "components/optimization_guide/core/model_execution/substitution.h"
#include "components/optimization_guide/core/optimization_guide_common.mojom.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/core/optimization_guide_logger.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom.h"
#include "services/on_device_model/ml/chrome_ml_audio_buffer.h"
#include "services/on_device_model/public/mojom/on_device_model.mojom.h"
#include "third_party/skia/include/core/SkBitmap.h"

namespace optimization_guide {

namespace {

bool Match(const SkBitmap& l, const SkBitmap& r) {
  CHECK(!l.isNull());
  CHECK(!r.isNull());
  if (l.info() != r.info()) {
    return false;
  }
  if (l.rowBytes() != r.rowBytes()) {
    return false;
  }
  if (l.pixelRef() == r.pixelRef()) {
    // They share the same data, they must be the same.
    return true;
  }
  // Pessimistically assume the images are different.
  return false;
}

bool Match(const on_device_model::mojom::AudioData& l,
           const on_device_model::mojom::AudioData& r) {
  return l.channel_count == r.channel_count && l.frame_count == r.frame_count &&
         l.sample_rate == r.sample_rate && l.data == r.data;
}

// Check if two pieces seem to be the same input.
bool Match(const on_device_model::mojom::InputPiecePtr& l,
           const on_device_model::mojom::InputPiecePtr& r) {
  if (l->which() != r->which()) {
    return false;
  }
  if (l->is_token()) {
    return l->get_token() == r->get_token();
  }
  if (l->is_text()) {
    return l->get_text() == r->get_text();
  }
  if (l->is_bitmap()) {
    return Match(l->get_bitmap(), r->get_bitmap());
  }
  if (l->is_audio()) {
    return Match(*l->get_audio(), *r->get_audio());
  }
  return false;
}

// Returns true iff `next` is a just an extension of `curr`.
size_t IsPrefix(const on_device_model::mojom::Input& curr,
                const on_device_model::mojom::Input& next) {
  if (curr.pieces.size() > next.pieces.size()) {
    return false;
  }
  for (size_t i = 0; i < curr.pieces.size(); i++) {
    if (!Match(curr.pieces[i], next.pieces[i])) {
      return false;
    }
  }
  return true;
}

// Get an input with only the pieces of `original` after `begin_pos`.
on_device_model::mojom::InputPtr GetSuffix(
    const on_device_model::mojom::Input& original,
    size_t begin_pos) {
  auto result = on_device_model::mojom::Input::New();
  for (auto it = original.pieces.begin() + begin_pos;
       it != original.pieces.end(); ++it) {
    result->pieces.push_back((*it)->Clone());
  }
  return result;
}

}  // namespace

OnDeviceOptions::Client::~Client() = default;

OnDeviceOptions::OnDeviceOptions() = default;
OnDeviceOptions::OnDeviceOptions(OnDeviceOptions&&) = default;
OnDeviceOptions::~OnDeviceOptions() = default;

OnDeviceOptions::OnDeviceOptions(const OnDeviceOptions& orig)
    : model_client(orig.model_client->Clone()),
      model_versions(orig.model_versions),
      base_model(orig.base_model),
      adapter(orig.adapter),
      token_limits(orig.token_limits),
      session_params(orig.session_params),
      logger(orig.logger) {}

bool OnDeviceOptions::ShouldUse() const {
  return model_client->ShouldUse();
}

OnDeviceContext::OnDeviceContext(OnDeviceOptions opts,
                                 mojom::OnDeviceFeature feature)
    : opts_(std::move(opts)), feature_(feature) {
  CHECK(opts_.session_params.sampling_params.has_value());
  clients_.set_disconnect_handler(base::BindRepeating(
      &OnDeviceContext::OnDisconnect, base::Unretained(this)));
}
OnDeviceContext::~OnDeviceContext() = default;

bool OnDeviceContext::SetInput(MultimodalMessageReadView request,
                               OnDeviceSession::SetInputCallback callback) {
  callback_ = std::move(callback);
  auto input =
      opts_.adapter->ConstructInputString(request, /*want_input_context=*/true);
  if (!input) {
    if (callback_) {
      std::move(callback_).Run(
          base::unexpected(OnDeviceError::kInvalidRequest));
    }
    return false;
  }
  if (session_ && IsPrefix(*input_, *input->input)) {
    // Update the existing session with just the new pieces.
    // We've already sent some of this input to the session, just update it
    // with the new pieces.
    size_t prefix_size = input_->pieces.size();
    input_ = std::move(input->input);
    if (prefix_size < input_->pieces.size()) {
      Append(GetSuffix(*input_, prefix_size));
    } else if (clients_.empty() && callback_) {
      std::move(callback_).Run(tokens_processed_);
    }
    return true;
  }
  // Keep the old session alive until the new session is ready. This prevents
  // the model from freeing resources that may be needed in the new session.
  auto old_session = std::move(session_);
  clients_.Clear();
  input_ = std::move(input->input);
  GetOrCreateSession();  // Start processing
  return true;
}

mojo::Remote<on_device_model::mojom::Session>&
OnDeviceContext::GetOrCreateSession() {
  DCHECK(opts_.ShouldUse());
  if (session_) {
    return session_;
  }
  auto params = on_device_model::mojom::SessionParams::New();
  params->capabilities = opts_.session_params.capabilities;
  params->top_k = opts_.session_params.sampling_params->top_k;
  params->temperature = opts_.session_params.sampling_params->temperature;
  opts_.model_client->StartSession(session_.BindNewPipeAndPassReceiver(),
                                   std::move(params));
  session_.set_disconnect_handler(
      base::BindOnce(&OnDeviceContext::OnDisconnect, base::Unretained(this)));
  session_->SetPriority(priority_);
  tokens_processed_ = 0;
  if (input_->pieces.size() > 0) {
    Append(input_->Clone());
  } else if (callback_) {
    std::move(callback_).Run(0);
  }
  return session_;
}

void OnDeviceContext::CloneSession(
    mojo::PendingReceiver<on_device_model::mojom::Session> clone,
    proto::OnDeviceModelServiceRequest* logged_request,
    bool ignore_context) {
  auto& session = GetOrCreateSession();
  if (input_ && !ignore_context && logged_request) {
    logged_request->set_input_context_string(OnDeviceInputToString(*input_));
    // TODO(crbug.com/406585895): This does not account for tokens in
    // outstanding Append() calls.
    logged_request->set_input_context_num_tokens_processed(tokens_processed_);
  }
  session->Clone(std::move(clone));
}

std::unique_ptr<OnDeviceContext> OnDeviceContext::Clone() {
  auto context = std::make_unique<OnDeviceContext>(opts_, feature_);
  context->input_ = input_.Clone();
  // TODO(crbug.com/406585895): This does not account for tokens in outstanding
  // Append() calls.
  context->tokens_processed_ = tokens_processed_;
  CloneSession(context->session_.BindNewPipeAndPassReceiver(),
               /*logged_request=*/nullptr, /*ignore_context=*/false);
  context->SetPriority(priority_);
  context->session_.set_disconnect_handler(base::BindOnce(
      &OnDeviceContext::OnDisconnect, base::Unretained(context.get())));
  return context;
}

void OnDeviceContext::SetPriority(on_device_model::mojom::Priority priority) {
  priority_ = priority;
  if (session_) {
    session_->SetPriority(priority);
  }
}

void OnDeviceContext::Append(on_device_model::mojom::InputPtr input) {
  auto options = on_device_model::mojom::AppendOptions::New();
  options->input = std::move(input);
  // TODO(crbug.com/406585895): Make token limits work consistently even when
  // input is split across multiple Append() calls.
  // tokens_processed_ here may be less than the number of tokens that have
  // actually been sent previously if there are currently outstanding Append
  // calls, or if this was Clone from another OnDeviceContext that had
  // outstanding Append calls.
  // Ideally, this should pass a number of tokens to reserve for later use,
  // rather than max_tokens for this call.
  options->max_tokens =
      opts_.token_limits.max_context_tokens - tokens_processed_;
  mojo::PendingRemote<on_device_model::mojom::ContextClient> pending;
  clients_.Add(this, pending.InitWithNewPipeAndPassReceiver());
  session_->Append(std::move(options), std::move(pending));
}

void OnDeviceContext::OnDisconnect() {
  session_.reset();
  clients_.Clear();
  tokens_processed_ = 0;
  if (callback_) {
    std::move(callback_).Run(base::unexpected(OnDeviceError::kGenericFailure));
  }
}

void OnDeviceContext::OnComplete(
    uint32_t tokens_processed,
    std::optional<base::TimeDelta> execution_duration) {
  tokens_processed_ += tokens_processed;
  clients_.Remove(clients_.current_receiver());
  base::UmaHistogramCounts10000(
      base::StrCat({"OptimizationGuide.ModelExecution."
                    "OnDeviceContextTokensProcessed.",
                    base::ToString(feature_)}),
      tokens_processed);
  if (clients_.empty()) {
    // Log once all pending Append() calls have completed, so that prefill (e.g.
    // from SetInput() at session creation) is visible in
    // chrome://on-device-internals separately from later executions.
    if (opts_.logger && opts_.logger->ShouldEnableDebugLogs()) {
      OPTIMIZATION_GUIDE_LOGGER(
          optimization_guide_common::mojom::LogSource::MODEL_EXECUTION,
          opts_.logger.get())
          << "Processed input context of "
          << base::NumberToString(tokens_processed_) << " tokens for "
          << base::ToString(feature_) << ":\n"
          << OnDeviceInputToString(*input_);
    }
    if (callback_) {
      // TODO(crbug.com/406585895): tokens_processed_ will not include tokens
      // that were processed when this OnDeviceContext was created by calling
      // Clone(). Ideally, OnComplete would receive the size of the remaining
      // buffer instead.
      std::move(callback_).Run(tokens_processed_);
    }
  }
}

}  // namespace optimization_guide
