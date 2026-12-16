// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/tracing/tracing_controller_impl.h"

#include <inttypes.h>

#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/cpu.h"
#include "base/dcheck_is_on.h"
#include "base/files/file_tracing.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/time_formatting.h"
#include "base/logging.h"
#include "base/memory/ref_counted_memory.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_view_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/system/sys_info.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "base/trace_event/trace_config.h"
#include "base/tracing/protos/grit/tracing_proto_resources.h"
#include "base/values.h"
#include "base/version_info/version_info.h"
#include "build/build_config.h"
#include "components/tracing/common/tracing_switches.h"
#include "components/variations/active_field_trials.h"
#include "content/browser/gpu/compositor_util.h"
#include "content/browser/gpu/gpu_data_manager_impl.h"
#include "content/browser/tracing/tracing_ui.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/service_process_host.h"
#include "content/public/browser/tracing_controller.h"
#include "content/public/browser/tracing_delegate.h"
#include "content/public/browser/tracing_service.h"
#include "content/public/common/content_client.h"
#include "gpu/config/gpu_info.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "net/base/network_change_notifier.h"
#include "net/log/net_log_util.h"
#include "services/tracing/public/cpp/perfetto/metadata_data_source.h"
#include "services/tracing/public/cpp/perfetto/perfetto_config.h"
#include "services/tracing/public/cpp/perfetto/perfetto_session.h"
#include "services/tracing/public/cpp/perfetto/perfetto_traced_process.h"
#include "services/tracing/public/cpp/trace_json_export_reader.h"
#include "services/tracing/public/cpp/tracing_features.h"
#include "services/tracing/public/mojom/constants.mojom.h"
#include "services/tracing/public/mojom/trace_json_exporter.mojom.h"
#include "third_party/icu/source/i18n/unicode/timezone.h"
#include "third_party/perfetto/include/perfetto/protozero/message.h"
#include "third_party/perfetto/include/perfetto/tracing/core/trace_config.h"
#include "third_party/perfetto/protos/perfetto/common/tracing_service_state.gen.h"
#include "third_party/perfetto/protos/perfetto/common/track_event_descriptor.gen.h"
#include "third_party/perfetto/protos/perfetto/trace/chrome/chrome_trace_event.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/extension_descriptor.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/trace_packet.pbzero.h"
#include "v8/include/v8-version-string.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/ash/components/system/statistics_provider.h"
#include "content/browser/tracing/cros_tracing_agent.h"
#endif

#if defined(CAST_TRACING_AGENT)
#include "content/browser/tracing/cast_tracing_agent.h"
#endif

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include "base/power_monitor/cpu_frequency_utils.h"
#include "base/win/registry.h"
#include "base/win/win_util.h"
#include "base/win/windows_version.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include <sys/time.h>
#include "content/browser/android/tracing_controller_android.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace content {

namespace {

inline constexpr char kNetConstantMetadataPrefix[] = "net-constant-";
inline constexpr char kUserAgentKey[] = "user-agent";
inline constexpr char kRevisionMetadataKey[] = "revision";

TracingControllerImpl* g_tracing_controller = nullptr;

void BindOopTraceJsonExporter(
    mojo::PendingReceiver<tracing::mojom::TraceJsonExporter> receiver) {
  ServiceProcessHost::Launch(std::move(receiver),
                             ServiceProcessHost::Options()
                                 .WithDisplayName("Trace JSON Exporter")
                                 .Pass());
}

// Returns whether |config| asks for the legacy JSON conversion, or nullopt if
// its data sources disagree. The setting applies to the whole session.
std::optional<bool> ConvertsToLegacyJson(const perfetto::TraceConfig& config) {
  std::optional<bool> converts;
  for (const auto& data_source : config.data_sources()) {
    const bool source_converts =
        data_source.config().chrome_config().convert_to_legacy_json();
    if (converts.value_or(source_converts) != source_converts) {
      return std::nullopt;
    }
    converts = source_converts;
  }
  return converts.value_or(false);
}

}  // namespace

TracingController* TracingController::GetInstance() {
  return TracingControllerImpl::GetInstance();
}

TracingControllerImpl::TracingControllerImpl(const TracingDelegate& delegate) {
  CHECK(!g_tracing_controller, base::NotFatalUntil::M159);
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  InitializeDataSources(delegate);
  g_tracing_controller = this;

#if BUILDFLAG(IS_CHROMEOS)
  // Bind hwclass once the statistics are available.
  ash::system::StatisticsProvider::GetInstance()
      ->ScheduleOnMachineStatisticsLoaded(
          base::BindOnce(&TracingControllerImpl::OnMachineStatisticsLoaded,
                         weak_ptr_factory_.GetWeakPtr()));
#endif

  tracing::PerfettoTracedProcess::Get().SetConsumerConnectionFactory(
      &GetTracingService, base::SingleThreadTaskRunner::GetCurrentDefault());
  tracing::TraceJsonExportReader::SetExporterBinder(
      base::BindRepeating(&BindOopTraceJsonExporter));
}

TracingControllerImpl::~TracingControllerImpl() {
  tracing::TraceJsonExportReader::SetExporterBinder(base::NullCallback());
}

void TracingControllerImpl::InitializeDataSources(
    const TracingDelegate& delegate) {
  // Metadata only needs to be installed in the browser process.
  tracing::MetadataDataSource::Register(
      base::SequencedTaskRunner::GetCurrentDefault(),
      {delegate.CreateSystemProfileMetadataRecorder(),
       base::BindRepeating(&TracingControllerImpl::RecorderMetadataToBundle)},
      {base::BindRepeating(&TracingControllerImpl::GenerateMetadataPacket)},
      delegate.CreateChromeMetadataPacketRecorder());

#if BUILDFLAG(IS_CHROMEOS)
  RegisterCrOSTracingDataSource();
#elif defined(CAST_TRACING_AGENT)
  RegisterCastTracingDataSource();
#endif
}

void TracingControllerImpl::ConnectToServiceIfNeeded() {
  if (!consumer_host_) {
    GetTracingService().BindConsumerHost(
        consumer_host_.BindNewPipeAndPassReceiver());
    consumer_host_.reset_on_disconnect();
  }
}

void TracingControllerImpl::RecorderMetadataToBundle(
    perfetto::protos::pbzero::ChromeEventBundle* bundle) {
  tracing::MetadataDataSource::AddMetadataToBundle(
      kRevisionMetadataKey, version_info::GetLastChange(), bundle);
  tracing::MetadataDataSource::AddMetadataToBundle(
      kUserAgentKey, GetContentClient()->browser()->GetUserAgent(), bundle);
  for (auto constant :
       net::GetNetConstants(net::NetConstantsRequestMode::kTracing)) {
    tracing::MetadataDataSource::AddMetadataToBundle(
        base::StrCat({kNetConstantMetadataPrefix, constant.first}),
        constant.second, bundle);
  }
}

void TracingControllerImpl::GenerateMetadataPacket(
    perfetto::protos::pbzero::TracePacket* handle,
    bool privacy_filtering_enabled) {
  if (privacy_filtering_enabled)
    return;

  auto* extension_descriptor = handle->BeginNestedMessage<protozero::Message>(
      perfetto::protos::pbzero::TracePacket::kExtensionDescriptorFieldNumber);
  scoped_refptr<base::RefCountedMemory> descriptor_bytes(
      GetContentClient()->GetDataResourceBytes(
          chrome_track_event_extension_descriptor));
  if (!descriptor_bytes)
    return;
  extension_descriptor->AppendBytes(
      perfetto::protos::pbzero::ExtensionDescriptor::kExtensionSetFieldNumber,
      descriptor_bytes->data(), descriptor_bytes->size());
}

TracingControllerImpl* TracingControllerImpl::GetInstance() {
  CHECK(g_tracing_controller, base::NotFatalUntil::M159);
  return g_tracing_controller;
}

bool TracingControllerImpl::GetCategories(GetCategoriesDoneCallback callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  ConnectToServiceIfNeeded();
  tracing::QueryTrackEventCategories(
      perfetto::Tracing::NewTrace(perfetto::BackendType::kCustomBackend),
      base::BindOnce(
          [](GetCategoriesDoneCallback callback,
             std::vector<perfetto::protos::gen::TrackEventCategory>
                 categories) {
            std::set<std::string> category_set;
            for (const auto& category : categories) {
              category_set.insert(category.name());
            }
            std::move(callback).Run(std::move(category_set));
          },
          std::move(callback)));
  return true;
}

bool TracingControllerImpl::GetTrackEventDescriptor(
    GetTrackEventDescriptorDoneCallback callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  ConnectToServiceIfNeeded();
  tracing::QueryTrackEventCategories(
      perfetto::Tracing::NewTrace(perfetto::BackendType::kCustomBackend),
      base::BindOnce(
          [](GetTrackEventDescriptorDoneCallback callback,
             std::vector<perfetto::protos::gen::TrackEventCategory>
                 categories) {
            perfetto::protos::gen::TrackEventDescriptor ted;
            for (const auto& category : categories) {
              *ted.add_available_categories() = category;
            }
            std::move(callback).Run(ted.SerializeAsArray());
          },
          std::move(callback)));
  return true;
}

bool TracingControllerImpl::StartTracingImpl(
    const base::trace_event::TraceConfig& trace_config,
    StartTracingDoneCallback callback,
    bool privacy_filtering_enabled) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  // TODO(chiniforooshan): The actual value should be received by callback and
  // this function should return void.
  if (IsTracing()) {
    // Do not allow updating trace config when process filter is not used.
    if (!trace_config_ || trace_config.process_filter_config().empty() ||
        trace_config_->process_filter_config().empty()) {
      return false;
    }
    // Make sure other parts of trace_config (besides process filter)
    // did not change.
    base::trace_event::TraceConfig old_config_copy(*trace_config_);
    base::trace_event::TraceConfig new_config_copy(trace_config);
    old_config_copy.SetProcessFilterConfig(
        base::trace_event::TraceConfig::ProcessFilterConfig());
    new_config_copy.SetProcessFilterConfig(
        base::trace_event::TraceConfig::ProcessFilterConfig());
    if (old_config_copy.ToString() != new_config_copy.ToString())
      return false;
  }
  trace_config_ =
      std::make_unique<base::trace_event::TraceConfig>(trace_config);

  return StartTracingSession(
      tracing::GetDefaultPerfettoConfig(trace_config, privacy_filtering_enabled,
                                        /*convert_to_legacy_json=*/true),
      std::move(callback), /*converts_to_legacy_json=*/true);
}

bool TracingControllerImpl::StartTracingWithPerfettoConfig(
    const perfetto::TraceConfig& perfetto_config,
    StartTracingDoneCallback callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  if (IsTracing()) {
    return false;
  }

  std::optional<bool> converts_to_legacy_json =
      ConvertsToLegacyJson(perfetto_config);
  if (!converts_to_legacy_json.has_value()) {
    DLOG(ERROR) << "Data sources disagree on convert_to_legacy_json";
    return false;
  }

  return StartTracingSession(perfetto_config, std::move(callback),
                             *converts_to_legacy_json);
}

bool TracingControllerImpl::StartTracingSession(
    perfetto::TraceConfig perfetto_config,
    StartTracingDoneCallback callback,
    bool converts_to_legacy_json) {
  CHECK(!tracing_session_host_, base::NotFatalUntil::M159);
  ConnectToServiceIfNeeded();

  output_format_ = converts_to_legacy_json ? TraceDataFormat::kLegacyJson
                                           : TraceDataFormat::kProtobuf;
  is_tracing_ = true;
  stop_requested_ = false;
  tracing_disabled_ = false;
  consumer_host_->EnableTracing(
      tracing_session_host_.BindNewPipeAndPassReceiver(),
      receiver_.BindNewPipeAndPassRemote(), std::move(perfetto_config),
      base::File());
  receiver_.set_disconnect_handler(base::BindOnce(
      &TracingControllerImpl::OnTracingFailed, base::Unretained(this)));
  tracing_session_host_.set_disconnect_handler(base::BindOnce(
      &TracingControllerImpl::OnTracingFailed, base::Unretained(this)));

  start_tracing_callback_ = std::move(callback);

  // TODO(chiniforooshan): The actual success value should be sent by the
  // callback asynchronously.
  return true;
}

bool TracingControllerImpl::StopTracing(
    const scoped_refptr<TraceDataEndpoint>& trace_data_endpoint) {
  return StopTracing(std::move(trace_data_endpoint), "");
}

bool TracingControllerImpl::StopTracing(
    const scoped_refptr<TraceDataEndpoint>& trace_data_endpoint,
    const std::string& agent_label) {
  // |agent_label| filters the converted JSON, so it is meaningless for a
  // protobuf trace.
  if (!IsTracing() || stop_requested_ || drainer_ || !tracing_session_host_ ||
      (output_format_ == TraceDataFormat::kProtobuf && !agent_label.empty())) {
    return false;
  }
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);

  stop_requested_ = true;
  trace_data_endpoint_ = std::move(trace_data_endpoint);
  is_data_complete_ = false;
  read_buffers_complete_ = false;

  if (output_format_ == TraceDataFormat::kProtobuf) {
    // Data sources may still be emitting samples while they are disabled, so
    // the buffers must not be read until OnTracingDisabled().
    if (tracing_disabled_) {
      StartProtobufRead();
    } else {
      tracing_session_host_->DisableTracing();
    }
  } else {
    mojo::ScopedDataPipeProducerHandle producer_handle;
    mojo::ScopedDataPipeConsumerHandle consumer_handle;
    MojoResult result =
        mojo::CreateDataPipe(nullptr, producer_handle, consumer_handle);
    if (result != MOJO_RESULT_OK) {
      CompleteFlush();
      return true;
    }

    drainer_ = std::make_unique<mojo::DataPipeDrainer>(
        this, std::move(consumer_handle));

    tracing_session_host_->DisableTracingAndEmitJson(
        agent_label, std::move(producer_handle),
        base::BindOnce(&TracingControllerImpl::OnReadBuffersComplete,
                       base::Unretained(this)));
  }

  // TODO(chiniforooshan): Is the return value used anywhere?
  return true;
}

bool TracingControllerImpl::GetTraceBufferUsage(
    GetTraceBufferUsageCallback callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);

  if (!tracing_session_host_) {
    std::move(callback).Run(0.0, 0);
    return true;
  }

  tracing_session_host_->RequestBufferUsage(base::BindOnce(
      [](GetTraceBufferUsageCallback callback, bool success, float percent_full,
         bool data_loss) { std::move(callback).Run(percent_full, 0); },
      std::move(callback)));
  // TODO(chiniforooshan): The actual success value should be sent by the
  // callback asynchronously.
  return true;
}

bool TracingControllerImpl::IsTracing() {
  return is_tracing_;
}

void TracingControllerImpl::OnTracingEnabled() {
  if (start_tracing_callback_)
    std::move(start_tracing_callback_).Run();
}

void TracingControllerImpl::OnTracingDisabled(bool tracing_succeeded) {
  // DisableTracingAndEmitJson() already reads the buffers for the JSON path.
  if (output_format_ != TraceDataFormat::kProtobuf) {
    return;
  }

  if (!tracing_succeeded) {
    VLOG(1) << "Tracing stopped with an error; draining available trace data";
  }
  tracing_disabled_ = true;
  if (stop_requested_ && !drainer_) {
    StartProtobufRead();
  }
}

void TracingControllerImpl::OnTracingFailed() {
  CompleteFlush();
}

void TracingControllerImpl::OnDataAvailable(base::span<const uint8_t> data) {
  if (trace_data_endpoint_) {
    trace_data_endpoint_->ReceiveTraceChunk(
        std::make_unique<std::string>(base::as_string_view(data)));
  }
}

void TracingControllerImpl::CompleteFlush() {
  output_format_ = TraceDataFormat::kLegacyJson;
  is_tracing_ = false;
  stop_requested_ = false;
  tracing_disabled_ = false;
  if (trace_data_endpoint_)
    trace_data_endpoint_->ReceivedTraceFinalContents();

  trace_data_endpoint_ = nullptr;
  trace_config_ = nullptr;
  drainer_ = nullptr;
  tracing_session_host_.reset();
  receiver_.reset();
  is_data_complete_ = false;
  read_buffers_complete_ = false;
}

void TracingControllerImpl::StartProtobufRead() {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  CHECK(stop_requested_);
  CHECK(tracing_disabled_);
  CHECK(tracing_session_host_);
  // A second read would replace the in-flight drainer.
  CHECK(!drainer_);

  mojo::ScopedDataPipeProducerHandle producer_handle;
  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  MojoResult result =
      mojo::CreateDataPipe(nullptr, producer_handle, consumer_handle);
  if (result != MOJO_RESULT_OK) {
    CompleteFlush();
    return;
  }

  drainer_ =
      std::make_unique<mojo::DataPipeDrainer>(this, std::move(consumer_handle));
  tracing_session_host_->ReadBuffers(
      std::move(producer_handle),
      base::BindOnce(&TracingControllerImpl::OnReadBuffersComplete,
                     base::Unretained(this)));
}

void TracingControllerImpl::OnDataComplete() {
  is_data_complete_ = true;
  if (read_buffers_complete_)
    CompleteFlush();
}

void TracingControllerImpl::OnReadBuffersComplete() {
  read_buffers_complete_ = true;
  if (is_data_complete_)
    CompleteFlush();
}

#if BUILDFLAG(IS_CHROMEOS)
void TracingControllerImpl::OnMachineStatisticsLoaded() {
  if (const std::optional<std::string_view> hardware_class =
          ash::system::StatisticsProvider::GetInstance()->GetMachineStatistic(
              ash::system::kHardwareClassKey)) {
    hardware_class_ = std::string(hardware_class.value());
  }
  are_statistics_loaded_ = true;
}
#endif

}  // namespace content
