// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/webaudio/script_processor_node.h"

#include <array>
#include <memory>

#include "base/synchronization/lock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_offline_audio_context_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_audiocontextrendersizecategory_unsignedlong.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/modules/webaudio/audio_buffer.h"
#include "third_party/blink/renderer/modules/webaudio/offline_audio_context.h"
#include "third_party/blink/renderer/modules/webaudio/oscillator_node.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"

namespace blink {

TEST(ScriptProcessorNodeTest, BufferLifetime) {
  test::TaskEnvironment task_environment;
  auto page = std::make_unique<DummyPageHolder>();
  OfflineAudioContext* context = OfflineAudioContext::Create(
      page->GetFrame().DomWindow(), 2, 1, 48000, ASSERT_NO_EXCEPTION);
  ScriptProcessorNode* node =
      context->createScriptProcessor(ASSERT_NO_EXCEPTION);
  ScriptProcessorHandler& handler =
      static_cast<ScriptProcessorHandler&>(node->Handler());
  {
    base::AutoLock locker(handler.GetBufferLock());
    EXPECT_EQ(2u, handler.shared_input_buffers_.size());
    EXPECT_EQ(2u, handler.shared_input_buffers_.size());
  }
  DeferredTaskHandler::GraphAutoLocker graph_locker(
      context->GetDeferredTaskHandler());
  handler.Dispose();
  // Buffers should live after dispose() because an audio thread is using
  // them.
  {
    base::AutoLock locker(handler.GetBufferLock());
    EXPECT_EQ(2u, handler.shared_input_buffers_.size());
    EXPECT_EQ(2u, handler.shared_input_buffers_.size());
  }
}

TEST(ScriptProcessorNodeTest, IncompatibleRenderQuantumSize) {
  test::TaskEnvironment task_environment;
  auto page = std::make_unique<DummyPageHolder>();

  OfflineAudioContextOptions* options = OfflineAudioContextOptions::Create();
  options->setNumberOfChannels(1);
  options->setLength(65536);
  options->setSampleRate(44100.0);
  options->setRenderSizeHint(
      MakeGarbageCollected<V8UnionAudioContextRenderSizeCategoryOrUnsignedLong>(
          32768u));
  OfflineAudioContext* context = OfflineAudioContext::Create(
      page->GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);
  ASSERT_EQ(context->renderQuantumSize(), 32768u);

  constexpr auto kTestSizes =
      std::to_array<uint32_t>({0, 256, 512, 1024, 2048, 4096, 8192, 16384});
  for (uint32_t size : kTestSizes) {
    DummyExceptionStateForTesting exception_state;
    ScriptProcessorNode* node =
        context->createScriptProcessor(size, 1, 1, exception_state);
    EXPECT_EQ(node, nullptr);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(exception_state.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kNotSupportedError);
  }
}

TEST(ScriptProcessorNodeTest, ConnectToAudioParam) {
  test::TaskEnvironment task_environment;
  auto page = std::make_unique<DummyPageHolder>();
  auto* context = OfflineAudioContext::Create(page->GetFrame().DomWindow(), 1,
                                              256, 48000, ASSERT_NO_EXCEPTION);
  auto* other_context = OfflineAudioContext::Create(
      page->GetFrame().DomWindow(), 1, 256, 48000, ASSERT_NO_EXCEPTION);
  OscillatorNode* oscillator = context->createOscillator(ASSERT_NO_EXCEPTION);
  OscillatorNode* other_oscillator =
      other_context->createOscillator(ASSERT_NO_EXCEPTION);
  ScriptProcessorNode* node =
      context->createScriptProcessor(256, 1, 0, ASSERT_NO_EXCEPTION);

  {
    DummyExceptionStateForTesting exception_state;
    node->connect(oscillator->frequency(), 0, exception_state);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(exception_state.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kInvalidAccessError);
    EXPECT_EQ(exception_state.Message(),
              "cannot connect a ScriptProcessorNode with 0 output channels to "
              "any AudioParam.");
  }
  {
    DummyExceptionStateForTesting exception_state;
    node->disconnect(oscillator->frequency(), exception_state);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(exception_state.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kInvalidAccessError);
  }
  {
    DummyExceptionStateForTesting exception_state;
    node->connect(oscillator->frequency(), 1, exception_state);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(exception_state.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kIndexSizeError);
  }
  {
    DummyExceptionStateForTesting exception_state;
    node->connect(other_oscillator->frequency(), 0, exception_state);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(exception_state.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kInvalidAccessError);
    EXPECT_EQ(exception_state.Message(),
              "cannot connect to an AudioParam belonging to a different audio "
              "context.");
  }

  ScriptProcessorNode* node_with_output =
      context->createScriptProcessor(256, 1, 1, ASSERT_NO_EXCEPTION);
  node_with_output->connect(oscillator->frequency(), 0, ASSERT_NO_EXCEPTION);
  ScriptProcessorNode* node_without_input =
      context->createScriptProcessor(256, 0, 1, ASSERT_NO_EXCEPTION);
  node_without_input->connect(oscillator->frequency(), 0, ASSERT_NO_EXCEPTION);
}

TEST(ScriptProcessorNodeTest, DispatchEventWithNullExternalBuffers) {
  test::TaskEnvironment task_environment;
  auto page = std::make_unique<DummyPageHolder>();
  auto* context = OfflineAudioContext::Create(page->GetFrame().DomWindow(), 1,
                                              256, 48000, ASSERT_NO_EXCEPTION);

  // Zero output channels leaves `external_output_buffer_` null.
  ScriptProcessorNode* zero_output_node =
      context->createScriptProcessor(256, 1, 0, ASSERT_NO_EXCEPTION);
  zero_output_node->DispatchEvent(0.0, 0);

  // Non-zero channels recover if external buffers were left null.
  ScriptProcessorNode* node =
      context->createScriptProcessor(256, 1, 1, ASSERT_NO_EXCEPTION);
  node->input_buffers_[0]->getChannelData(0)->AsSpan()[0] = 0.5f;
  node->output_buffers_[0]->getChannelData(0)->AsSpan()[0] = 0.75f;
  node->external_input_buffer_ = nullptr;
  node->external_output_buffer_ = nullptr;
  node->DispatchEvent(0.0, 0);
  ASSERT_NE(node->external_input_buffer_, nullptr);
  ASSERT_NE(node->external_output_buffer_, nullptr);
  EXPECT_EQ(node->external_input_buffer_->getChannelData(0)->AsSpan()[0], 0.5f);
  EXPECT_EQ(node->output_buffers_[0]->getChannelData(0)->AsSpan()[0], 0.0f);
}

}  // namespace blink
