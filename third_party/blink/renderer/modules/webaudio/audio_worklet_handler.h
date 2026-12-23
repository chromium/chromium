// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_WEBAUDIO_AUDIO_WORKLET_HANDLER_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_WEBAUDIO_AUDIO_WORKLET_HANDLER_H_

#include <memory>

#include "base/containers/span.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/types/expected.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_audio_worklet_node_options.h"
#include "third_party/blink/renderer/modules/modules_export.h"
#include "third_party/blink/renderer/modules/webaudio/audio_node.h"
#include "third_party/blink/renderer/modules/webaudio/audio_param_map.h"
#include "third_party/blink/renderer/modules/webaudio/audio_worklet_processor_error_details.h"
#include "third_party/blink/renderer/platform/audio/audio_array.h"
#include "third_party/blink/renderer/platform/heap/cross_thread_persistent.h"
#include "third_party/blink/renderer/platform/wtf/threading.h"

namespace blink {

class AudioNodeInput;
class AudioWorkletProcessor;

class MODULES_EXPORT AudioWorkletHandler final : public AudioHandler {
 public:
  static scoped_refptr<AudioWorkletHandler> Create(
      AudioNode&,
      float sample_rate,
      String name,
      HashMap<String, scoped_refptr<AudioParamHandler>> param_handler_map,
      const AudioWorkletNodeOptions*);

  ~AudioWorkletHandler() override;

  // Called from render thread.
  void Process(uint32_t frames_to_process) override;

  void CheckNumberOfChannelsForInput(AudioNodeInput*) override;
  void UpdatePullStatusIfNeeded() override;

  double TailTime() const override;
  double LatencyTime() const override { return 0; }

  String Name() const { return name_; }

  // Sets `AudioWorkletProcessor` or notifies the main thread on construction
  // failure. MUST be called from the render thread.
  void SetProcessorOnRenderThread(
      base::expected<AudioWorkletProcessor*, AudioWorkletProcessorErrorDetails>
          result);

  bool IsProcessorActive() const { return is_processor_active_; }
  void MarkProcessorInactiveOnMainThread();

 private:
  AudioWorkletHandler(
      AudioNode&,
      float sample_rate,
      String name,
      HashMap<String, scoped_refptr<AudioParamHandler>> param_handler_map,
      const AudioWorkletNodeOptions*);

  // TODO(crbug.com/40268877): The tail time of AudioWorkletNode is decided by
  // the active processing flag. So it doesn't need an automatic tail time
  // management from the renderer.
  bool RequiresTailProcessing() const override { return true; }

  void NotifyProcessorError(
      const AudioWorkletProcessorErrorDetails& error_details);

  bool HasActiveInputs();
  void FinishProcessorOnRenderThread();

  const String name_;

  double tail_time_ = std::numeric_limits<double>::infinity();

  // MUST be set/used by render thread.
  CrossThreadPersistent<AudioWorkletProcessor> processor_;

  // Keeps the reference of AudioBus objects from AudioNodeInput and
  // AudioNodeOutput in order to pass them to AudioWorkletProcessor.
  Vector<scoped_refptr<AudioBus>> inputs_;
  Vector<scoped_refptr<AudioBus>> outputs_;

  // For unconnected outputs, the handler needs to provide an AudioBus object
  // to the AudioWorkletProcessor.
  Vector<scoped_refptr<AudioBus>> unconnected_outputs_;

  HashMap<String, scoped_refptr<AudioParamHandler>> param_handler_map_;
  HashMap<String, std::unique_ptr<AudioFloatArray>> param_buffers_;
  HashMap<String, base::span<const float>> param_value_map_;

  scoped_refptr<base::SingleThreadTaskRunner> main_thread_task_runner_;

  // Used only if number of inputs and outputs are 1.
  bool is_output_channel_count_given_ = false;

  // The active flag of the AudioWorkletProcessor is used to decide the
  // lifecycle of an AudioWorkletNode and its handler. This flag becomes false
  // when a processor stops invoking the user-defined `process()` callback.
  bool is_processor_active_ = true;

  // The active source flag of the AudioWorkletProcessor, which is updated by
  // the return value of the user-defined `process()` callback.
  bool is_active_source_ = true;

  // Pre-bound WeakPtr to this handler. Storing it on the main thread avoids
  // calling GetWeakPtr() on the WeakPtrFactory from the audio thread (which is
  // not thread-safe). The audio thread can then safely copy this pre-bound
  // WeakPtr to post tasks back to the main thread.
  base::WeakPtr<AudioWorkletHandler> weak_this_;

  base::WeakPtrFactory<AudioWorkletHandler> weak_ptr_factory_{this};
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_WEBAUDIO_AUDIO_WORKLET_HANDLER_H_
