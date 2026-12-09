// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/output_volume_monitor_linux.h"

#include <pulse/pulseaudio.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>

#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "base/scoped_native_library.h"
#include "base/sequence_checker.h"
#include "chrome/browser/ttc/core/async_output_volume_monitor.h"

namespace ttc {

namespace {

constexpr char kDefaultSinkName[] = "@DEFAULT_SINK@";

// Dynamically loaded subset of libpulse.so.0 (works with both PulseAudio and
// PipeWire's pipewire-pulse compatibility server). Loaded once per process and
// never unloaded via dlclose().
struct LoadedPulseApi {
  LoadedPulseApi() {
    library = base::ScopedNativeLibrary(
        base::FilePath(FILE_PATH_LITERAL("libpulse.so.0")));
    if (!library.is_valid()) {
      return;
    }

    auto load = [this](auto& fn, const char* name) {
      fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(
          library.GetFunctionPointer(name));
      return fn != nullptr;
    };

    loaded =
        load(api.threaded_mainloop_new, "pa_threaded_mainloop_new") &&
        load(api.threaded_mainloop_free, "pa_threaded_mainloop_free") &&
        load(api.threaded_mainloop_start, "pa_threaded_mainloop_start") &&
        load(api.threaded_mainloop_stop, "pa_threaded_mainloop_stop") &&
        load(api.threaded_mainloop_lock, "pa_threaded_mainloop_lock") &&
        load(api.threaded_mainloop_unlock, "pa_threaded_mainloop_unlock") &&
        load(api.threaded_mainloop_get_api, "pa_threaded_mainloop_get_api") &&
        load(api.context_new, "pa_context_new") &&
        load(api.context_unref, "pa_context_unref") &&
        load(api.context_connect, "pa_context_connect") &&
        load(api.context_disconnect, "pa_context_disconnect") &&
        load(api.context_get_state, "pa_context_get_state") &&
        load(api.context_set_state_callback, "pa_context_set_state_callback") &&
        load(api.context_set_subscribe_callback,
             "pa_context_set_subscribe_callback") &&
        load(api.context_subscribe, "pa_context_subscribe") &&
        load(api.context_get_sink_info_by_name,
             "pa_context_get_sink_info_by_name") &&
        load(api.operation_unref, "pa_operation_unref");
  }

  base::ScopedNativeLibrary library;
  PulseApi api;
  bool loaded = false;
};

// Must be called from a MayBlock() sequence.
std::optional<PulseApi> GetPulseApi() {
  static base::NoDestructor<LoadedPulseApi> loaded;
  return loaded->loaded ? std::optional<PulseApi>(loaded->api) : std::nullopt;
}

std::optional<float> ComputeVolumeLevel(const pa_cvolume& volume) {
  if (volume.channels == 0 || volume.channels > PA_CHANNELS_MAX) {
    return std::nullopt;
  }
  pa_volume_t max_volume = 0;
  for (const pa_volume_t channel_volume :
       base::span(volume.values).first(volume.channels)) {
    if (channel_volume == PA_VOLUME_INVALID || channel_volume > PA_VOLUME_MAX) {
      return std::nullopt;
    }
    max_volume = std::max(max_volume, channel_volume);
  }
  const float normalized = static_cast<float>(
      static_cast<double>(max_volume) / static_cast<double>(PA_VOLUME_NORM));
  return std::clamp(normalized, 0.0f, 1.0f);
}

// Runs dlopen("libpulse.so.0"), PulseAudio connection, and mainloop teardown
// on a MayBlock() worker sequence so the browser UI thread never blocks.
class Backend : public AsyncOutputVolumeMonitor::Backend {
 public:
  Backend(AsyncOutputVolumeMonitor::StateCallback on_state,
          std::optional<PulseApi> pulse_api)
      : on_state_(std::move(on_state)), pulse_(std::move(pulse_api)) {
    Start();
  }

  Backend(const Backend&) = delete;
  Backend& operator=(const Backend&) = delete;

  ~Backend() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    StopPulse();
  }

 private:
  void Start() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (!pulse_) {
      pulse_ = GetPulseApi();
    }
    if (!pulse_) {
      return;
    }

    mainloop_ = pulse_->threaded_mainloop_new();
    if (!mainloop_) {
      return;
    }

    pa_mainloop_api* api = pulse_->threaded_mainloop_get_api(mainloop_);
    context_ = pulse_->context_new(api, "Chrome TTC");
    if (!context_) {
      StopPulse();
      return;
    }

    pulse_->context_set_state_callback(context_, &ContextStateCallback, this);
    if (pulse_->context_connect(context_, nullptr, PA_CONTEXT_NOAUTOSPAWN,
                                nullptr) < 0) {
      StopPulse();
      return;
    }

    if (pulse_->threaded_mainloop_start(mainloop_) < 0) {
      StopPulse();
      return;
    }
    mainloop_started_ = true;
  }

  void StopPulse() {
    if (!pulse_ || !mainloop_) {
      return;
    }
    pa_threaded_mainloop* mainloop = mainloop_.ExtractAsDangling();
    if (context_) {
      pa_context* context = context_.ExtractAsDangling();
      if (mainloop_started_) {
        pulse_->threaded_mainloop_lock(mainloop);
      }
      pulse_->context_set_state_callback(context, nullptr, nullptr);
      pulse_->context_set_subscribe_callback(context, nullptr, nullptr);
      pulse_->context_disconnect(context);
      pulse_->context_unref(context);
      if (mainloop_started_) {
        pulse_->threaded_mainloop_unlock(mainloop);
      }
    }
    if (mainloop_started_) {
      // Synchronously joins the PulseAudio thread before `this` is destroyed.
      pulse_->threaded_mainloop_stop(mainloop);
      mainloop_started_ = false;
    }
    pulse_->threaded_mainloop_free(mainloop);
  }

  static void ContextStateCallback(pa_context* context, void* userdata) {
    auto* self = static_cast<Backend*>(userdata);
    const pa_context_state_t state = self->pulse_->context_get_state(context);
    if (state == PA_CONTEXT_READY) {
      self->pulse_->context_set_subscribe_callback(context, &SubscribeCallback,
                                                   self);
      pa_operation* sub = self->pulse_->context_subscribe(
          context,
          static_cast<pa_subscription_mask_t>(PA_SUBSCRIPTION_MASK_SINK |
                                              PA_SUBSCRIPTION_MASK_SERVER),
          nullptr, nullptr);
      if (sub) {
        self->pulse_->operation_unref(sub);
      }
      RequestDefaultSinkInfo(context, self);
    } else if (state == PA_CONTEXT_FAILED || state == PA_CONTEXT_TERMINATED) {
      self->on_state_.Run(std::nullopt);
    }
  }

  static void SubscribeCallback(pa_context* context,
                                pa_subscription_event_type_t type,
                                uint32_t /*index*/,
                                void* userdata) {
    const auto facility = type & PA_SUBSCRIPTION_EVENT_FACILITY_MASK;
    if (facility == PA_SUBSCRIPTION_EVENT_SINK ||
        facility == PA_SUBSCRIPTION_EVENT_SERVER) {
      auto* self = static_cast<Backend*>(userdata);
      RequestDefaultSinkInfo(context, self);
    }
  }

  static void RequestDefaultSinkInfo(pa_context* context, Backend* self) {
    pa_operation* op = self->pulse_->context_get_sink_info_by_name(
        context, kDefaultSinkName, &SinkInfoCallback, self);
    if (op) {
      self->pulse_->operation_unref(op);
    }
  }

  static void SinkInfoCallback(pa_context* /*context*/,
                               const pa_sink_info* info,
                               int eol,
                               void* userdata) {
    auto* self = static_cast<Backend*>(userdata);
    if (eol < 0) {
      self->on_state_.Run(std::nullopt);
      return;
    }
    if (!info) {
      return;
    }
    self->on_state_.Run(OutputVolumeState{
        .muted = info->mute != 0,
        .level = ComputeVolumeLevel(info->volume),
    });
  }

  SEQUENCE_CHECKER(sequence_checker_);
  const AsyncOutputVolumeMonitor::StateCallback on_state_;
  std::optional<PulseApi> pulse_;
  raw_ptr<pa_threaded_mainloop> mainloop_ = nullptr;
  raw_ptr<pa_context> context_ = nullptr;
  bool mainloop_started_ = false;
};

std::unique_ptr<OutputVolumeMonitor> CreateMonitor(
    OutputVolumeMonitor::StateChangedCallback callback,
    std::optional<PulseApi> pulse_api) {
  auto factory = base::BindOnce(
      [](std::optional<PulseApi> bound_api,
         AsyncOutputVolumeMonitor::StateCallback on_state)
          -> std::unique_ptr<AsyncOutputVolumeMonitor::Backend> {
        return std::make_unique<Backend>(std::move(on_state),
                                         std::move(bound_api));
      },
      std::move(pulse_api));
  return std::make_unique<AsyncOutputVolumeMonitor>(std::move(callback),
                                                    std::move(factory));
}

}  // namespace

std::unique_ptr<OutputVolumeMonitor> CreateOutputVolumeMonitorLinuxForTesting(
    OutputVolumeMonitor::StateChangedCallback callback,
    PulseApi pulse_api) {
  return CreateMonitor(std::move(callback), std::move(pulse_api));
}

// static
std::unique_ptr<OutputVolumeMonitor> OutputVolumeMonitor::CreateForPlatform(
    StateChangedCallback callback) {
  return CreateMonitor(std::move(callback), std::nullopt);
}

}  // namespace ttc
