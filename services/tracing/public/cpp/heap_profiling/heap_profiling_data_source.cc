// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/tracing/public/cpp/heap_profiling/heap_profiling_data_source.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/profiler/module_cache.h"
#include "base/sampling_heap_profiler/poisson_allocation_sampler.h"
#include "base/sampling_heap_profiler/sampling_heap_profiler.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/trace_event/trace_event.h"
#include "services/tracing/public/cpp/heap_profiling/tracing_heap_profile_builder.h"
#include "services/tracing/public/cpp/perfetto/perfetto_data_source_names.h"
#include "third_party/perfetto/include/perfetto/tracing/core/data_source_descriptor.h"
#include "third_party/perfetto/include/perfetto/tracing/internal/tracing_muxer.h"
#include "third_party/perfetto/include/perfetto/tracing/trace_writer_base.h"
#include "third_party/perfetto/include/perfetto/tracing/track.h"
#include "third_party/perfetto/protos/perfetto/config/chrome/sampling_heap_profiler.gen.h"
#include "third_party/perfetto/protos/perfetto/trace/trace_packet.pbzero.h"

namespace tracing {

using perfetto::protos::gen::ChromeConfig;

class HeapProfilingDataSource::HeapSampler {
 public:
  HeapSampler(base::TimeDelta interval,
              base::SamplingHeapProfiler::Session session,
              std::unique_ptr<perfetto::TraceWriterBase> trace_writer)
      : session_(session), trace_writer_(std::move(trace_writer)) {
    if (!interval.is_zero()) {
      timer_.Start(FROM_HERE, interval, this, &HeapSampler::OnTimer);
    }
  }

  ~HeapSampler() {
    base::SamplingHeapProfiler::Get()->Stop(session_);
  }

  void ClearIncrementalState() {
    incr_state_ = HeapProfilingIncrementalState();
  }

  void Flush(base::OnceClosure flush_complete_callback) {
    EmitSamples();
    if (trace_writer_) {
      trace_writer_->Flush();
    }
    if (flush_complete_callback) {
      std::move(flush_complete_callback).Run();
    }
  }

 private:
  void OnTimer() { EmitSamples(); }

  void EmitSamples() {
    if (!trace_writer_) {
      return;
    }
    auto samples = base::SamplingHeapProfiler::Get()->GetSamples(session_);
    WriteSamples(samples, module_cache_);
  }

  void WriteSamples(
      const std::vector<base::SamplingHeapProfiler::Sample>& samples,
      base::ModuleCache& module_cache) {
    if (samples.empty()) {
      return;
    }
    if (incr_state_.was_cleared) {
      // Ensure the process track descriptor is written, so that Trace Processor
      // can resolve process names and types without requiring track_event to
      // emit events.
      perfetto::internal::TrackRegistry::Get()->SerializeTrack(
          perfetto::ProcessTrack::Current(), trace_writer_->NewTracePacket());
    }
    uint64_t timestamp = TRACE_TIME_TICKS_NOW().since_origin().InNanoseconds();
    TracingHeapProfileBuilder builder(&incr_state_);
    for (const auto& sample : samples) {
      auto packet = trace_writer_->NewTracePacket();
      packet->set_timestamp(timestamp);
      builder.WriteSample(packet.get(), sample, module_cache);
    }
  }

  base::SamplingHeapProfiler::Session session_;
  std::unique_ptr<perfetto::TraceWriterBase> trace_writer_;
  HeapProfilingIncrementalState incr_state_;
  base::ModuleCache module_cache_;
  base::RepeatingTimer timer_;
};

// static
void HeapProfilingDataSource::Register() {
  perfetto::DataSourceDescriptor desc;
  desc.set_name(kNativeHeapProfilerSourceName);
  perfetto::DataSource<HeapProfilingDataSource>::Register(desc);
}

HeapProfilingDataSource::HeapProfilingDataSource() = default;
HeapProfilingDataSource::~HeapProfilingDataSource() = default;

void HeapProfilingDataSource::OnSetup(const SetupArgs& args) {
  const std::string& raw_config =
      args.config->chromium_sampling_heap_profiler_raw();
  if (!raw_config.empty()) {
    perfetto::protos::gen::ChromiumSamplingHeapProfilerConfig config;
    if (config.ParseFromArray(raw_config.data(), raw_config.size())) {
      sampling_interval_bytes_ = config.sampling_interval_bytes();
      dump_interval_ms_ = config.sampling_interval_ms();
    }
  }

  if (sampling_interval_bytes_ == 0) {
    sampling_interval_bytes_ =
        base::PoissonAllocationSampler::kDefaultSamplingIntervalBytes;
  }

  session_ = base::SamplingHeapProfiler::Get()->Start(
      base::ByteSize(sampling_interval_bytes_),
      base::SamplingHeapProfiler::Priority::kInteractive);
  if (!session_) {
    DLOG(WARNING) << "Failed to start SamplingHeapProfiler session";
  }
}

void HeapProfilingDataSource::OnStart(const StartArgs& args) {
  if (!session_) {
    return;
  }

  base::TimeDelta dump_interval = base::Milliseconds(dump_interval_ms_);

  sampler_ = base::SequenceBound<HeapSampler>(
      base::ThreadPool::CreateSequencedTaskRunner(
          {base::TaskPriority::USER_VISIBLE,
           base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN}),
      dump_interval, *session_,
      CreateTraceWriter(args.internal_instance_index));
}

void HeapProfilingDataSource::OnFlush(const FlushArgs& args) {
  if (!sampler_) {
    return;
  }
  if (args.flush_flags.reason() == perfetto::FlushFlags::Reason::kTraceStop) {
    // Skip the pre-stop flush: OnStop() will emit the final samples, so
    // emitting here would duplicate them.
    return;
  }
  auto flush_complete_callback = args.HandleFlushAsynchronously();
  base::OnceClosure cb = base::BindOnce([](auto callback) { callback(); },
                                        flush_complete_callback);
  sampler_.AsyncCall(&HeapSampler::Flush).WithArgs(std::move(cb));
}

void HeapProfilingDataSource::OnStop(const StopArgs& args) {
  if (!sampler_) {
    return;
  }
  // Emit the final samples, whether or not the session was flushed before
  // stopping, and acknowledge the stop once they're committed.
  auto stop_complete_callback = args.HandleStopAsynchronously();
  base::OnceClosure cb =
      base::BindOnce([](auto callback) { callback(); }, stop_complete_callback);
  sampler_.AsyncCall(&HeapSampler::Flush).WithArgs(std::move(cb));
  // Destroys the sampler on its sequence after the final flush.
  sampler_.Reset();
}

void HeapProfilingDataSource::WillClearIncrementalState(
    const ClearIncrementalStateArgs& args) {
  if (sampler_) {
    sampler_.AsyncCall(&HeapSampler::ClearIncrementalState);
  }
}

}  // namespace tracing

PERFETTO_DEFINE_DATA_SOURCE_STATIC_MEMBERS_WITH_ATTRS(
    COMPONENT_EXPORT(TRACING_CPP),
    tracing::HeapProfilingDataSource);

// This should go after PERFETTO_DEFINE_DATA_SOURCE_STATIC_MEMBERS_WITH_ATTRS
// to avoid instantiation of type() template method before specialization.
// static
std::unique_ptr<perfetto::TraceWriterBase>
tracing::HeapProfilingDataSource::CreateTraceWriter(uint32_t instance_index) {
  perfetto::internal::DataSourceStaticState* static_state =
      perfetto::DataSourceHelper<HeapProfilingDataSource>::type()
          .static_state();
  perfetto::internal::DataSourceState* instance_state =
      static_state->TryGet(instance_index);
  if (!instance_state) {
    return nullptr;
  }
  return perfetto::internal::TracingMuxer::Get()->CreateTraceWriter(
      static_state, instance_index, instance_state,
      perfetto::BufferExhaustedPolicy::kDrop);
}
