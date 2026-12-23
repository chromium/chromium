// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_WEBAUDIO_AUDIO_WORKLET_GLOBAL_SCOPE_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_WEBAUDIO_AUDIO_WORKLET_GLOBAL_SCOPE_H_

#include "base/memory/raw_ptr.h"
#include "base/types/expected.h"
#include "third_party/blink/public/common/messaging/message_port_channel.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_audio_param_descriptor.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/workers/worklet_global_scope.h"
#include "third_party/blink/renderer/modules/modules_export.h"
#include "third_party/blink/renderer/modules/webaudio/audio_worklet_processor_error_details.h"
#include "third_party/blink/renderer/platform/audio/audio_array.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"

namespace blink {

class AudioWorkletObjectProxy;
class AudioWorkletProcessor;
class AudioWorkletProcessorDefinition;
class CrossThreadAudioWorkletProcessorInfo;
class ExceptionState;
class MessagePort;
class MessagePortChannel;
class SerializedScriptValue;
class V8BlinkAudioWorkletProcessorConstructor;
class WorkletPerformance;
struct GlobalScopeCreationParams;

// The storage for the construction of AudioWorkletProcessor, contains the
// processor name and MessageChannelPort object.
class MODULES_EXPORT ProcessorCreationParams final {
  USING_FAST_MALLOC(ProcessorCreationParams);

 public:
  ProcessorCreationParams(const String& name,
                          MessagePortChannel message_port_channel)
      : name_(name), message_port_channel_(message_port_channel) {}

  ~ProcessorCreationParams() = default;

  const String& Name() const { return name_; }
  MessagePortChannel PortChannel() const { return message_port_channel_; }

 private:
  const String name_;
  MessagePortChannel message_port_channel_;
};

// This is constructed and destroyed on a worker thread, and all methods also
// must be called on the worker thread.
class MODULES_EXPORT AudioWorkletGlobalScope final : public WorkletGlobalScope {
  DEFINE_WRAPPERTYPEINFO();

 public:
  AudioWorkletGlobalScope(std::unique_ptr<GlobalScopeCreationParams>,
                          WorkerThread*);
  ~AudioWorkletGlobalScope() override;

  bool IsAudioWorkletGlobalScope() const final { return true; }
  void Dispose() final;
  bool IsClosing() const final { return is_closing_; }

  void registerProcessor(
      const String& name,
      V8BlinkAudioWorkletProcessorConstructor* processor_ctor,
      ExceptionState&);

  // Creates an instance of AudioWorkletProcessor from a registered name.
  // This is invoked by AudioWorkletMessagingProxy upon the construction of
  // AudioWorkletNode.
  //
  // On success, the returned processor is non-null. Returns
  // `AudioWorkletProcessorErrorDetails` if `node_options` cannot be
  // deserialized, or if the user-supplied constructor throws or does not
  // return an AudioWorkletProcessor.
  base::expected<AudioWorkletProcessor*, AudioWorkletProcessorErrorDetails>
  CreateProcessor(const String& name,
                  MessagePortChannel message_port_channel,
                  scoped_refptr<SerializedScriptValue> node_options);

  AudioWorkletProcessorDefinition* FindDefinition(const String& name) const;

  unsigned NumberOfRegisteredDefinitions() const;

  std::unique_ptr<Vector<CrossThreadAudioWorkletProcessorInfo>>
  WorkletProcessorInfoListForSynchronization();

  // Gets `processor_creation_params_` for the processor construction. If there
  // is no on-going processor construction, this MUST return `nullptr`.
  std::unique_ptr<ProcessorCreationParams> GetProcessorCreationParams();

  void SetCurrentFrame(size_t current_frame);
  void SetSampleRate(float sample_rate);
  void SetRenderQuantumSize(uint32_t render_quantum_size);

  // IDL
  uint64_t currentFrame() const { return current_frame_; }
  double currentTime() const;
  MessagePort* port() const { return port_.Get(); }
  WorkletPerformance* performance() const { return performance_.Get(); }
  float sampleRate() const { return sample_rate_; }
  uint32_t renderQuantumSize() const { return render_quantum_size_; }

  void SetPort(MessagePort*);

  void Trace(Visitor*) const override;

  // Returns the token that uniquely identifies this worklet.
  const AudioWorkletToken& GetAudioWorkletToken() const { return token_; }
  WorkletToken GetWorkletToken() const final { return token_; }
  ExecutionContextToken GetExecutionContextToken() const final {
    return token_;
  }

  void SetObjectProxy(AudioWorkletObjectProxy&);

 private:
  using ProcessorDefinitionMap =
      HeapHashMap<String, Member<AudioWorkletProcessorDefinition>>;

  network::mojom::RequestDestination GetDestination() const override {
    return network::mojom::RequestDestination::kAudioWorklet;
  }

  bool is_closing_ = false;

  ProcessorDefinitionMap processor_definition_map_;

  // Gets set when the processor construction is invoked, and cleared out after
  // the construction. See the comment in `CreateProcessor()` method for the
  // detail.
  std::unique_ptr<ProcessorCreationParams> processor_creation_params_;

  size_t current_frame_ = 0;
  Member<MessagePort> port_;
  Member<WorkletPerformance> performance_;
  float sample_rate_ = 0.0f;
  uint32_t render_quantum_size_ = 128;

  // Default initialized to generate a distinct token for this worklet.
  const AudioWorkletToken token_;

  // AudioWorkletObjectProxy manages the cross-thread messaging to
  // AudioWorkletMessagingProxy on the main thread. AudioWorkletObjectProxy
  // outlives AudioWorkletGlobalScope, this raw pointer is safe.
  raw_ptr<AudioWorkletObjectProxy> object_proxy_ = nullptr;
};

template <>
struct DowncastTraits<AudioWorkletGlobalScope> {
  static bool AllowFrom(const ExecutionContext& context) {
    return context.IsAudioWorkletGlobalScope();
  }
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_WEBAUDIO_AUDIO_WORKLET_GLOBAL_SCOPE_H_
