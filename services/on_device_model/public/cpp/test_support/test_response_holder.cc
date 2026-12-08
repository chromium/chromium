// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/on_device_model/public/cpp/test_support/test_response_holder.h"

#include "base/functional/bind.h"

namespace on_device_model {

TestResponseHolder::TestResponseHolder() = default;

TestResponseHolder::~TestResponseHolder() = default;

void TestResponseHolder::OnResponse(mojom::ResponseChunkPtr chunk) {
  if (chunk->thought.has_value()) {
    thoughts_.push_back(*chunk->thought);
  }
  if (!chunk->text.empty() || !chunk->thought.has_value()) {
    responses_.push_back(chunk->text);
  }
  if (disconnect_on_message_) {
    Disconnect();
  }
}

void TestResponseHolder::OnComplete(mojom::ResponseSummaryPtr summary) {
  complete_ = true;
  output_token_count_ = summary->output_token_count;
  OnCompleted();
}

void TestResponseHolder::OnToolCalls(
    std::vector<mojom::ToolCallPtr> tool_calls) {
  for (auto& tool_call : tool_calls) {
    tool_calls_.push_back(std::move(tool_call));
  }
}

void TestResponseHolder::DisconnectOnMessage() {
  disconnect_on_message_ = true;
}

TestAsrResponseHolder::TestAsrResponseHolder() = default;
TestAsrResponseHolder::~TestAsrResponseHolder() = default;

void TestAsrResponseHolder::OnResponse(
    std::vector<mojom::SpeechRecognitionResultPtr> results) {
  for (const auto& r : results) {
    responses_.push_back(r->transcript);
  }
  if (wait_for_response_) {
    wait_for_response_ = false;
    OnCompleted();
  }
}

void TestAsrResponseHolder::OnComplete() {}

TestContextClient::TestContextClient() = default;
TestContextClient::~TestContextClient() = default;

mojo::PendingRemote<mojom::ContextClient> TestContextClient::BindRemote() {
  return receiver_.BindNewPipeAndPassRemote();
}

int TestContextClient::WaitForCompletion() {
  run_loop_.Run();
  return tokens_processed_;
}

void TestContextClient::OnComplete(
    uint32_t tokens_processed,
    std::optional<base::TimeDelta> execution_duration) {
  tokens_processed_ = tokens_processed;
  run_loop_.Quit();
}

}  // namespace on_device_model
