// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/webnn/tflite/graph_impl_litert.h"

#include <algorithm>

#include "base/command_line.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/files/file_util.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_macros.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/system/sys_info.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/types/expected_macros.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "services/webnn/buildflags.h"
#include "services/webnn/error.h"
#include "services/webnn/public/cpp/webnn_trace.h"
#include "services/webnn/public/cpp/webnn_types.h"
#include "services/webnn/public/mojom/webnn_context_provider.mojom.h"
#include "services/webnn/public/mojom/webnn_device.mojom.h"
#include "services/webnn/public/mojom/webnn_error.mojom.h"
#include "services/webnn/public/mojom/webnn_graph.mojom.h"
#include "services/webnn/tflite/buffer_content_tflite.h"
#include "services/webnn/tflite/context_impl_litert.h"
#include "services/webnn/tflite/graph_builder_tflite.h"
#include "services/webnn/tflite/tensor_impl_tflite.h"
#include "services/webnn/webnn_constant_operand.h"
#include "services/webnn/webnn_graph_impl.h"
#include "services/webnn/webnn_switches.h"
#include "services/webnn/webnn_utils.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "third_party/dawn/include/dawn/native/DawnNative.h"
#include "third_party/dawn/include/dawn/webgpu.h"
#include "third_party/flatbuffers/src/include/flatbuffers/flatbuffers.h"
#include "third_party/litert/buildflags.h"
#include "third_party/litert/src/litert/c/litert_common.h"
#include "third_party/litert/src/litert/cc/litert_compiled_model.h"
#include "third_party/litert/src/litert/cc/litert_element_type.h"
#include "third_party/litert/src/litert/cc/litert_environment.h"
#include "third_party/litert/src/litert/cc/litert_environment_options.h"
#include "third_party/litert/src/litert/cc/litert_expected.h"
#include "third_party/litert/src/litert/cc/litert_layout.h"
#include "third_party/litert/src/litert/cc/litert_model.h"
#include "third_party/litert/src/litert/cc/litert_options.h"
#include "third_party/litert/src/litert/cc/litert_ranked_tensor_type.h"
#include "third_party/litert/src/litert/cc/litert_tensor_buffer.h"
#include "third_party/litert/src/litert/cc/options/litert_gpu_options.h"
#include "third_party/litert/src/litert/core/buffer_error_reporter.h"
#include "third_party/litert/src/tflite/tools/verifier.h"

#if BUILDFLAG(BUILD_LITERT_WITH_ML_DRIFT)
#include "third_party/litert/src/litert/c/internal/litert_accelerator_def.h"

extern "C" const LiteRtAcceleratorDef LiteRtAcceleratorImpl;
#endif

#if BUILDFLAG(BUILD_LITERT_WITH_XNNPACK)
#include "third_party/litert/src/tflite/delegates/xnnpack/xnnpack_delegate.h"
#include "third_party/xnnpack/src/include/xnnpack.h"  // nogncheck
#endif

#if BUILDFLAG(WEBNN_ENABLE_TFLITE_PROFILER)
#include "third_party/litert/src/litert/cc/litert_profiler.h"
#endif

namespace webnn::litert {

namespace {

using ::webnn::tflite::BufferContent;
using ::webnn::tflite::TensorDescriptor;

void RunClosure(void* user_data) {
  if (!user_data) {
    return;
  }
  const auto* closure = static_cast<const base::RepeatingClosure*>(user_data);
  if (!closure->is_null()) {
    closure->Run();
  }
}

void DumpModelToFile(const flatbuffers::DetachedBuffer& model_content) {
  base::ThreadPool::PostTask(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
       base::TaskShutdownBehavior::BLOCK_SHUTDOWN},
      base::BindOnce(
          [](std::vector<uint8_t> data) {
            static uint64_t dump_count = 0;
            base::FilePath dump_directory =
                base::CommandLine::ForCurrentProcess()->GetSwitchValuePath(
                    switches::kWebNNTfliteDumpModel);
            base::FilePath dump_path = dump_directory.AppendASCII(
                base::StringPrintf("model%d.tflite", dump_count++));
            base::WriteFile(dump_path, data);
          },
          base::ToVector(model_content)));
}

::litert::ElementType GetLiteRtElementType(OperandDataType data_type) {
  switch (data_type) {
    case OperandDataType::kFloat32:
      return ::litert::ElementType::Float32;
    case OperandDataType::kFloat16:
      return ::litert::ElementType::Float16;
    case OperandDataType::kInt32:
      return ::litert::ElementType::Int32;
    case OperandDataType::kUint32:
      return ::litert::ElementType::UInt32;
    case OperandDataType::kInt64:
      return ::litert::ElementType::Int64;
    case OperandDataType::kUint64:
      return ::litert::ElementType::UInt64;
    case OperandDataType::kInt8:
      return ::litert::ElementType::Int8;
    case OperandDataType::kUint8:
      return ::litert::ElementType::UInt8;
    case OperandDataType::kInt4:
      return ::litert::ElementType::Int4;
    default:
      return ::litert::ElementType::None;
  }
}

bool CheckShapeMatch(base::span<const uint32_t> expected_shape,
                     base::span<const int32_t> actual_shape) {
  return std::ranges::equal(
      expected_shape, actual_shape, [](uint32_t a, int32_t b) {
        return base::IsValueInRangeForNumericType<int32_t>(a) &&
               static_cast<int32_t>(a) == b;
      });
}

template <typename T>
base::expected<T, mojom::ErrorPtr> AsBaseExpected(
    ::litert::Expected<T> result,
    std::string_view error_message = "") {
  if (result.HasValue()) {
    if constexpr (std::is_void_v<T>) {
      return base::ok();
    } else {
      return std::move(result.Value());
    }
  }
  std::string message(result.Error().Message());
  if (!error_message.empty()) {
    message = base::StrCat({error_message, ": ", message});
  }
  return base::unexpected(
      mojom::Error::New(mojom::Error::Code::kUnknownError, std::move(message)));
}

}  // namespace

SharedWebGpuResources::SharedWebGpuResources(
    scoped_refptr<base::SequencedTaskRunner> owning_task_runner,
    WebGpuContextProperties properties)
    : base::RefCountedDeleteOnSequence<SharedWebGpuResources>(
          std::move(owning_task_runner)),
      properties_(std::move(properties)),
      flush_callback_{
          .callback = &RunClosure,
          .user_data = &properties_.webgpu_flush,
      } {
  CHECK(properties_.IsValid());
}

SharedWebGpuResources::~SharedWebGpuResources() = default;

// Represents the non-thread-safe collection of resources associated with a
// particular graph and compute context.
class GraphImplLiteRt::ComputeResources {
 public:
  static base::expected<std::unique_ptr<ComputeResources>, mojom::ErrorPtr>
  Create(mojom::Device context_device,
         bool is_xnnpack_enabled,
         scoped_refptr<SharedWebGpuResources> webgpu_resources,
         tflite::GraphBuilderTflite::Result build_graph_result) {
    auto self = std::make_unique<ComputeResources>(
        std::move(build_graph_result.input_name_to_descriptor),
        std::move(build_graph_result.output_name_to_descriptor));
    self->webgpu_resources_ = std::move(webgpu_resources);

    self->model_content_ = std::move(build_graph_result.buffer);
    if (base::CommandLine::ForCurrentProcess()->HasSwitch(
            switches::kWebNNTfliteDumpModel)) {
      DumpModelToFile(self->model_content_);
    }

    ::litert::BufferErrorReporter error_reporter;
    if (!::tflite::Verify(self->model_content_.data(),
                          self->model_content_.size(), &error_reporter)) {
      return base::unexpected(mojom::Error::New(
          mojom::Error::Code::kUnknownError,
          error_reporter.NumErrors() == 0
              ? "Failed to verify TFLite FlatBuffer model."
              : base::StrCat({"Failed to verify TFLite FlatBuffer model: ",
                              error_reporter.message()})));
    }

    ASSIGN_OR_RETURN(::litert::Options compilation_options,
                     self->GetCompilationOptions(
                         context_device, is_xnnpack_enabled,
                         build_graph_result.graph_requires_fp32_precision));

    self->weights_file_ = std::make_unique<::litert::ScopedFile>(
        build_graph_result.weights_file.TakePlatformFile());

    compilation_options.SetExternalWeightScopedFile(
        *self->weights_file_,
        std::move(build_graph_result.weights_section_map));

    std::vector<::litert::EnvironmentOptions::Option> env_options;
    if (context_device == mojom::Device::kGpu) {
#if BUILDFLAG(BUILD_LITERT_WITH_ML_DRIFT)
      env_options.emplace_back(
          ::litert::EnvironmentOptions::Tag::kSystemGpuAcceleratorHandle,
          static_cast<const void*>(&LiteRtAcceleratorImpl));
#endif
      const DawnProcTable* dawn_procs =
          self->webgpu_resources_
              ? static_cast<const DawnProcTable*>(
                    self->webgpu_resources_->properties().dawn_procs.get())
              : &dawn::native::GetProcs();
      if (dawn_procs) {
        env_options.emplace_back(
            ::litert::EnvironmentOptions::Tag::kWebGpuProcs,
            reinterpret_cast<int64_t>(dawn_procs));
      }
      if (self->webgpu_resources_) {
        WGPUDevice c_device =
            self->webgpu_resources_->properties().wgpu_device.get();
        CHECK(c_device);
        CHECK(dawn_procs);
        env_options.emplace_back(
            ::litert::EnvironmentOptions::Tag::kWebGpuDevice,
            reinterpret_cast<int64_t>(c_device));
        // Retain an owning reference to the device's default queue as LiteRT
        // only stores a non-owning `WGPUQueue` pointer in
        // `GpuEnvironmentOptions`.
        self->wgpu_queue_ = dawn_procs->deviceGetQueue(c_device);
        env_options.emplace_back(
            ::litert::EnvironmentOptions::Tag::kWebGpuQueue,
            reinterpret_cast<int64_t>(self->wgpu_queue_.get()));
        if (const LiteRtWebGpuFlushCallback* flush_callback =
                self->webgpu_resources_->flush_callback()) {
          env_options.emplace_back(
              ::litert::EnvironmentOptions::Tag::kWebGpuFlushCallback,
              reinterpret_cast<int64_t>(flush_callback));
        }
      }
    }
    ASSIGN_OR_RETURN(
        self->env_,
        AsBaseExpected(::litert::Environment::Create(
            ::litert::EnvironmentOptions(absl::MakeConstSpan(env_options)))));

    ASSIGN_OR_RETURN(
        self->model_,
        AsBaseExpected(::litert::CompiledModel::Create(
            *self->env_,
            ::litert::BufferRef<uint8_t>(absl::MakeSpan(self->model_content_)),
            compilation_options)));

    // The profiler (if enabled) must be initialized before tensors are
    // allocated.
#if BUILDFLAG(WEBNN_ENABLE_TFLITE_PROFILER)
    ASSIGN_OR_RETURN(self->profiler_,
                     AsBaseExpected(self->model_->GetProfiler()));
#endif
    ASSIGN_OR_RETURN(auto delegation_metrics,
                     AsBaseExpected(self->model_->GetDelegationMetrics()));
    LiteRtHwAcceleratorSet active_accelerators = kLiteRtHwAcceleratorNone;
    int total_delegated_nodes = 0;
    for (const auto& accelerator : delegation_metrics.accelerators) {
      if (accelerator.delegated_node_count > 0) {
        active_accelerators |= accelerator.hardware_type;
        total_delegated_nodes += accelerator.delegated_node_count;
      }
    }
    if (total_delegated_nodes < delegation_metrics.total_node_count ||
        active_accelerators == kLiteRtHwAcceleratorNone) {
      active_accelerators |= kLiteRtHwAcceleratorCpu;
    }
    if (active_accelerators & kLiteRtHwAcceleratorGpu) {
      self->devices.push_back(mojom::Device::kGpu);
    }
    if (active_accelerators & kLiteRtHwAcceleratorNpu) {
      self->devices.push_back(mojom::Device::kNpu);
    }
    if (active_accelerators & kLiteRtHwAcceleratorCpu) {
      self->devices.push_back(mojom::Device::kCpu);
    }

    for (const auto& [name, input] : self->input_name_to_descriptor) {
      self->input_tensor_types.push_back(::litert::RankedTensorType(
          GetLiteRtElementType(input.descriptor.data_type()),
          ::litert::Layout(
              ::litert::Dimensions(input.descriptor.shape().begin(),
                                   input.descriptor.shape().end()))));
    }

    ASSIGN_OR_RETURN(auto output_layouts,
                     AsBaseExpected(self->model_->GetOutputTensorLayouts(
                                        /*signature_index=*/0,
                                        /*update_allocation=*/true),
                                    "Failed to get output tensor layouts"));

    if (self->output_name_to_descriptor.size() != output_layouts.size()) {
      return base::unexpected(mojom::Error::New(
          mojom::Error::Code::kUnknownError,
          base::StringPrintf(
              "The number of outputs in the model (%zu) doesn't match the "
              "expected number of outputs (%zu).",
              output_layouts.size(), self->output_name_to_descriptor.size())));
    }

    for (size_t i = 0; i < self->output_name_to_descriptor.size(); ++i) {
      const auto& [name, output] = self->output_name_to_descriptor[i];
      auto& layout = output_layouts[i];
      // For scalar outputs the LiteRT tensor rank is 1 but the WebNN output
      // rank is 0, so we skip the shape check for this case.
      if (!output.descriptor.shape().empty() &&
          !CheckShapeMatch(output.descriptor.shape(), layout.Dimensions())) {
        return base::unexpected(mojom::Error::New(
            mojom::Error::Code::kUnknownError,
            base::StringPrintf(
                "The shape of output tensor '%s' doesn't match the model's "
                "output shape.",
                name.c_str())));
      }

      auto tensor_type = ::litert::RankedTensorType(
          GetLiteRtElementType(output.descriptor.data_type()),
          std::move(layout));
      ASSIGN_OR_RETURN(auto required_bytes,
                       AsBaseExpected(tensor_type.Bytes()));
      if (output.descriptor.PackedByteLength() != required_bytes) {
        return base::unexpected(mojom::Error::New(
            mojom::Error::Code::kUnknownError,
            base::StringPrintf(
                "Output buffer size (%zu bytes) is different from "
                "the required size (%zu bytes) for output "
                "tensor '%s'",
                output.descriptor.PackedByteLength(),
                static_cast<size_t>(required_bytes), name.c_str())));
      }
      self->output_tensor_types.push_back(std::move(tensor_type));
    }

    // LiteRT reports host-only buffer requirements for a graph input or
    // output that a node running on the CPU also uses (a partially delegated
    // graph). A GPU-resident tensor bound there would be locked around every
    // run (blocking readback / upload), so remember those positions and let
    // `DispatchImpl` move such tensors to host memory once.
    if (self->webgpu_resources_) {
      auto is_cpu_shared =
          [](::litert::Expected<::litert::TensorBufferRequirements>
                 requirements) {
            if (!requirements) {
              return true;
            }
            auto types = requirements->SupportedTypes();
            return !types ||
                   !std::ranges::contains(
                       *types, ::litert::TensorBufferType::kWebGpuBufferPacked);
          };
      // The model has no signature, so LiteRT looks an input up by its tensor
      // name as a C string, which ends at an embedded null character. Two
      // input names that only differ after one resolve to the same entry, and
      // LiteRT crashes querying the other, so keep all inputs in host memory
      // instead. (Output names like that already fail in
      // GetOutputTensorLayouts() above.)
      const bool skip_inputs = std::ranges::any_of(
          self->input_name_to_descriptor, [](const auto& entry) {
            return entry.first.find('\0') != std::string::npos;
          });
      constexpr size_t kSignatureIndex = 0;
      for (size_t i = 0; i < self->input_name_to_descriptor.size(); ++i) {
        const auto& [name, input] = self->input_name_to_descriptor[i];
        if (skip_inputs ||
            is_cpu_shared(
                self->model_->GetInputBufferRequirements(kSignatureIndex, i))) {
          VLOG(1) << "[WebNN] An MLTensor bound to graph input '" << name
                  << "' is kept in host memory.";
          self->cpu_shared_tensor_indices.insert(input.tensor_index);
        }
      }
      for (size_t i = 0; i < self->output_name_to_descriptor.size(); ++i) {
        const auto& [name, output] = self->output_name_to_descriptor[i];
        if (is_cpu_shared(self->model_->GetOutputBufferRequirements(
                kSignatureIndex, i))) {
          VLOG(1) << "[WebNN] An MLTensor bound to graph output '" << name
                  << "' is kept in host memory.";
          self->cpu_shared_tensor_indices.insert(output.tensor_index);
        }
      }
    }

    return self;
  }

  ComputeResources(std::vector<std::pair<std::string, TensorDescriptor>>
                       input_name_to_descriptor,
                   std::vector<std::pair<std::string, TensorDescriptor>>
                       output_name_to_descriptor)
      : input_name_to_descriptor(std::move(input_name_to_descriptor)),
        output_name_to_descriptor(std::move(output_name_to_descriptor)) {}

  ~ComputeResources() {
#if BUILDFLAG(WEBNN_ENABLE_TFLITE_PROFILER)
    if (model_) {
      auto profile_summary = profiler_.GetProfileSummary(model_->Get());
      if (profile_summary) {
        VLOG(1) << "LiteRt Profiler Summary:\n" << *profile_summary;
      } else {
        VLOG(1) << "Failed to get LiteRt profiler summary: "
                << profile_summary.Error().Message();
      }
    }
#endif
    // Reset `model_` and `env_` before releasing `wgpu_queue_` and
    // `webgpu_resources_` so LiteRT finishes any cleanup (and unregisters its
    // `WGPUDevice` flush callback) while our queue reference and shared WebGPU
    // resources are still alive.
    model_.reset();
    env_.reset();
    if (wgpu_queue_) {
      CHECK(webgpu_resources_);
      const DawnProcTable* dawn_procs = static_cast<const DawnProcTable*>(
          webgpu_resources_->properties().dawn_procs.get());
      CHECK(dawn_procs);
      dawn_procs->queueRelease(wgpu_queue_.ExtractAsDangling());
    }
  }

  base::expected<void, mojom::ErrorPtr> DoDispatchImpl(
      const base::flat_map<std::string, scoped_refptr<WebNNTensorImpl>>&
          named_inputs,
      const base::flat_map<std::string, scoped_refptr<WebNNTensorImpl>>&
          named_outputs,
      ScopedTrace& scoped_trace) {
    SCOPED_UMA_HISTOGRAM_TIMER("WebNN.LiteRT.TimingMs.Inference");

    scoped_trace.AddStep("Set up input and output buffers");

    // The caller guarantees that all expected tensors have been provided.
    //
    // A GPU-resident tensor (see BufferContent) is handed to LiteRT as a
    // packed WebGPU tensor buffer on the context's device. The ML Drift
    // delegate registers exactly that type as the requirement of every graph
    // input and output, so it binds the buffer on the GPU (a converter kernel
    // handles the layout) and skips the per-output download after dispatch.
    auto create_litert_buffer = [this](const BufferContent& buffer,
                                       const ::litert::RankedTensorType& type)
        -> ::litert::Expected<::litert::TensorBuffer> {
      if (buffer.IsGpu()) {
        return ::litert::TensorBuffer::CreateFromWebGpuBuffer(
            *env_, type, ::litert::TensorBufferType::kWebGpuBufferPacked,
            reinterpret_cast<LiteRtWGPUBuffer>(buffer.wgpu_buffer()),
            buffer.AllocatedSize());
      }
      return ::litert::TensorBuffer::CreateFromHostMemory(
          *env_, type, buffer.AsSpan().data(), buffer.AllocatedSize());
    };

    std::vector<::litert::TensorBuffer> input_buffers;
    input_buffers.reserve(input_name_to_descriptor.size());
    for (size_t i = 0; i < input_name_to_descriptor.size(); ++i) {
      const std::string& name = input_name_to_descriptor[i].first;
      const BufferContent& buffer =
          static_cast<tflite::TensorImplTflite*>(named_inputs.at(name).get())
              ->GetBufferContent();
      ASSIGN_OR_RETURN(
          auto litert_buffer,
          AsBaseExpected(create_litert_buffer(buffer, input_tensor_types[i]),
                         "Failed to create input LiteRT buffer"));
      input_buffers.push_back(std::move(litert_buffer));
    }

    std::vector<::litert::TensorBuffer> output_buffers;
    output_buffers.reserve(output_name_to_descriptor.size());
    for (size_t i = 0; i < output_name_to_descriptor.size(); ++i) {
      const std::string& name = output_name_to_descriptor[i].first;
      const BufferContent& buffer =
          static_cast<tflite::TensorImplTflite*>(named_outputs.at(name).get())
              ->GetBufferContent();
      ASSIGN_OR_RETURN(
          auto litert_buffer,
          AsBaseExpected(create_litert_buffer(buffer, output_tensor_types[i]),
                         "Failed to create output LiteRT buffer"));
      output_buffers.push_back(std::move(litert_buffer));
    }

    scoped_trace.AddStep("Run inference");
#if BUILDFLAG(WEBNN_ENABLE_TFLITE_PROFILER)
    profiler_.StartProfiling();
#endif
    auto status = model_->Run(input_buffers, output_buffers);
#if BUILDFLAG(WEBNN_ENABLE_TFLITE_PROFILER)
    profiler_.StopProfiling();
#endif
    // With GPU-resident outputs nothing in Run() waits on the GPU, so nothing
    // has flushed the wire yet; send the submitted work now rather than with
    // the next readTensor.
    if (webgpu_resources_) {
      webgpu_resources_->properties().webgpu_flush.Run();
    }

    if (!status) {
      return base::unexpected(mojom::Error::New(
          mojom::Error::Code::kUnknownError,
          base::StrCat({"Failed to compute: ", status.Error().Message()})));
    }

    return base::ok();
  }

  void DoDispatch(
      base::flat_map<std::string, scoped_refptr<WebNNTensorImpl>> named_inputs,
      base::flat_map<std::string, scoped_refptr<WebNNTensorImpl>> named_outputs,
      ScopedTrace scoped_trace) {
    auto result = DoDispatchImpl(named_inputs, named_outputs, scoped_trace);
    if (!result.has_value()) {
      LOG(ERROR) << result.error()->message;
    }
  }

  std::vector<mojom::Device> devices;

  // Graph inputs and outputs (TFLite tensor indices) that a node running on
  // the CPU also uses; see `Create()`.
  base::flat_set<int> cpu_shared_tensor_indices;

  std::vector<std::pair<std::string, TensorDescriptor>>
      input_name_to_descriptor;
  std::vector<std::pair<std::string, TensorDescriptor>>
      output_name_to_descriptor;

  std::vector<::litert::RankedTensorType> input_tensor_types;
  std::vector<::litert::RankedTensorType> output_tensor_types;

 private:
  base::expected<::litert::Options, mojom::ErrorPtr> GetCompilationOptions(
      mojom::Device context_device,
      bool is_xnnpack_enabled,
      bool graph_requires_fp32_precision) {
    auto options = ::litert::Options::Create();
    if (!options) {
      return base::unexpected(
          mojom::Error::New(mojom::Error::Code::kUnknownError,
                            base::StringPrintf("Unable to create Options: %s",
                                               options.Error().Message())));
    }
    ::litert::HwAcceleratorSet accelerators(::litert::HwAccelerators::kNone);

    // TODO(crbug.com/454732289): Support NPU accelerator.
    if (context_device == mojom::Device::kNpu) {
      accelerators |= ::litert::HwAccelerators::kNpu;
    }

    if (context_device == mojom::Device::kGpu) {
      accelerators |= ::litert::HwAccelerators::kGpu;
      auto gpu_options = options->GetGpuOptions();
      if (!gpu_options) {
        return base::unexpected(mojom::Error::New(
            mojom::Error::Code::kUnknownError,
            base::StringPrintf("Unable to create GPU Options: %s",
                               gpu_options.Error().Message())));
      }
      gpu_options->SetPrecision(graph_requires_fp32_precision
                                    ? ::litert::GpuOptions::Precision::kFp32
                                    : ::litert::GpuOptions::Precision::kFp16);
      // Explicitly disable constant tensor sharing because WebNN only builds
      // single-subgraph models so it's not necessary. This avoids some
      // shared-weight path bugs in ML Drift.
      gpu_options->EnableConstantTensorSharing(false);
      // Explicitly select ML Drift's IrModel vs legacy GraphFloat32 pipeline so
      // behavior stays controlled by `kWebNNLiteRTUseIrModel` regardless of
      // upstream LiteRT defaults.
      gpu_options->SetUseIrModel(
          base::FeatureList::IsEnabled(kWebNNLiteRTUseIrModel));
    }
#if BUILDFLAG(BUILD_LITERT_WITH_XNNPACK)
    accelerators |= ::litert::HwAccelerators::kCpu;
    auto cpu_options = options->GetCpuOptions();
    if (!cpu_options) {
      return base::unexpected(mojom::Error::New(
          mojom::Error::Code::kUnknownError,
          base::StringPrintf("Unable to create CPU Options: %s",
                             cpu_options.Error().Message())));
    }
    // Fall back to LiteRT's built-in optimized kernels when `xnn_initialize()`
    // failed during `WebNNContextImpl` construction.
    if (!is_xnnpack_enabled) {
      cpu_options->SetKernelMode(kLiteRtCpuKernelModeBuiltin);
    }
#if BUILDFLAG(WEBNN_ENABLE_TFLITE_PROFILER)
    // `SetXNNPackFlags` only applies to the XNNPACK kernel mode; skip it
    // when falling back to LiteRT's built-in kernels.
    if (is_xnnpack_enabled) {
      cpu_options->SetXNNPackFlags(XNN_FLAG_BASIC_PROFILING);
    }
    auto runtime_options = options->GetRuntimeOptions();
    if (!runtime_options) {
      return base::unexpected(mojom::Error::New(
          mojom::Error::Code::kUnknownError,
          base::StringPrintf("Unable to create Runtime Options: %s",
                             runtime_options.Error().Message())));
    }
    runtime_options->SetEnableProfiling(true);
#endif
    // On a lower-end system, use only one thread for 1 or 2 cores, use half
    // of the cores for less than 8 cores. On systems with more cores, the max
    // number threads is 4 to be used for inference.
    int num_of_threads =
        std::min(4, (base::SysInfo::NumberOfProcessors() + 1) / 2);
    cpu_options->SetNumThreads(num_of_threads);
#endif
    auto set_accelerators_status =
        options->SetHardwareAccelerators(accelerators);
    if (!set_accelerators_status) {
      return base::unexpected(mojom::Error::New(
          mojom::Error::Code::kUnknownError,
          base::StringPrintf("Unable to set HW Accelerators: %s",
                             set_accelerators_status.Error().Message())));
    }
    return std::move(*options);
  }

  scoped_refptr<SharedWebGpuResources> webgpu_resources_;
  raw_ptr<WGPUQueueImpl> wgpu_queue_ = nullptr;
  std::unique_ptr<::litert::ScopedFile> weights_file_;
  flatbuffers::DetachedBuffer model_content_;
  std::optional<::litert::Environment> env_;
  std::optional<::litert::CompiledModel> model_;

#if BUILDFLAG(WEBNN_ENABLE_TFLITE_PROFILER)
  ::litert::Profiler profiler_;
#endif
};

// static
void GraphImplLiteRt::CreateAndBuild(
    mojom::GraphInfoPtr graph_info,
    ComputeResourceInfo compute_resource_info,
    base::flat_map<OperandId, std::unique_ptr<WebNNConstantOperand>>
        constant_operands,
    ContextImplLiteRt& context,
    scoped_refptr<SharedWebGpuResources> webgpu_resources,
    base::File weights_file,
    mojo::PendingRemote<mojom::WeightsFileSession> session,
    WebNNContextImpl::CreateGraphImplCallback callback) {
  base::flat_map<OperandId, base::flat_set<OperationId>>
      operand_to_dependent_operations =
          std::move(compute_resource_info.operand_to_dependent_operations);
  base::flat_map<OperandId, OperationId> operand_to_producing_operation =
      std::move(compute_resource_info.operand_to_producing_operation);

  mojo::SharedRemote<mojom::WeightsFileSession> shared_session;
  if (session.is_valid()) {
    // Bind on the context sequence: `SharedRemote` needs a sequenced
    // task runner. Once bound it can be sync-called from any thread.
    shared_session =
        mojo::SharedRemote<mojom::WeightsFileSession>(std::move(session));
  }
  // Keep a ref for `DidBuildGraph` to call `Finalize` after the build.
  mojo::SharedRemote<mojom::WeightsFileSession> session_for_finalize =
      shared_session;

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE,
      {base::TaskPriority::USER_BLOCKING,
       base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN, base::MayBlock(),
       base::WithBaseSyncPrimitives()},
      base::BindOnce(&GraphImplLiteRt::BuildGraphOnBackgroundThread,
                     context.properties(), context.options().device,
                     std::move(graph_info), std::move(constant_operands),
                     std::move(operand_to_dependent_operations),
                     std::move(operand_to_producing_operation),
                     std::move(weights_file), std::move(shared_session)),
      base::BindOnce(&GraphImplLiteRt::DidBuildGraph, context.AsWeakPtr(),
                     std::move(compute_resource_info), context.options().device,
                     context.IsXNNPackInitialized(),
                     std::move(webgpu_resources),
                     std::move(session_for_finalize), std::move(callback)));
}

// static
base::expected<tflite::GraphBuilderTflite::Result, mojom::ErrorPtr>
GraphImplLiteRt::BuildGraphOnBackgroundThread(
    ContextProperties context_properties,
    mojom::Device context_device,
    mojom::GraphInfoPtr graph_info,
    base::flat_map<OperandId, std::unique_ptr<WebNNConstantOperand>>
        constant_operands,
    base::flat_map<OperandId, base::flat_set<OperationId>>
        operand_to_dependent_operations,
    base::flat_map<OperandId, OperationId> operand_to_producing_operation,
    base::File weights_file,
    mojo::SharedRemote<mojom::WeightsFileSession> shared_session) {
  SCOPED_UMA_HISTOGRAM_TIMER("WebNN.LiteRT.TimingMs.GraphBuild");

  ASSIGN_OR_RETURN(tflite::GraphBuilderTflite::Result result,
                   tflite::GraphBuilderTflite::CreateAndBuild(
                       context_properties, context_device, *graph_info,
                       std::move(constant_operands),
                       std::move(operand_to_dependent_operations),
                       std::move(operand_to_producing_operation),
                       std::move(weights_file), std::move(shared_session),
                       /*use_external_buffer=*/true),
                   [](std::string error) {
                     return mojom::Error::New(
                         mojom::Error::Code::kNotSupportedError,
                         std::move(error));
                   });
  return result;
}

// static
void GraphImplLiteRt::DidBuildGraph(
    base::WeakPtr<WebNNContextImpl> context,
    ComputeResourceInfo compute_resource_info,
    mojom::Device context_device,
    bool is_xnnpack_enabled,
    scoped_refptr<SharedWebGpuResources> webgpu_resources,
    mojo::SharedRemote<mojom::WeightsFileSession> session,
    WebNNContextImpl::CreateGraphImplCallback callback,
    base::expected<tflite::GraphBuilderTflite::Result, mojom::ErrorPtr>
        result) {
  if (!context) {
    return;
  }
  if (!result.has_value()) {
    std::move(callback).Run(base::unexpected(std::move(result.error())));
    return;
  }

  if (session) {
    // Call `Finalize` on the session; move `session` into the reply closure so
    // the pipe stays open until the browser replies, then drops on closure
    // exit.
    mojom::WeightsFileSession* session_ptr = session.get();
    session_ptr->Finalize(base::BindOnce(
        [](mojo::SharedRemote<mojom::WeightsFileSession> /*session_keepalive*/,
           base::WeakPtr<WebNNContextImpl> context,
           ComputeResourceInfo compute_resource_info,
           mojom::Device context_device, bool is_xnnpack_enabled,
           scoped_refptr<SharedWebGpuResources> webgpu_resources,
           WebNNContextImpl::CreateGraphImplCallback callback,
           tflite::GraphBuilderTflite::Result build_result,
           base::File sealed_file) {
          if (!context) {
            return;
          }
          if (!sealed_file.IsValid()) {
            std::move(callback).Run(base::unexpected(
                mojom::Error::New(mojom::Error::Code::kUnknownError,
                                  "Failed to finalize weights file.")));
            return;
          }
          build_result.weights_file = std::move(sealed_file);
          DispatchCreateComputeResources(
              std::move(context), std::move(compute_resource_info),
              context_device, is_xnnpack_enabled, std::move(webgpu_resources),
              std::move(callback), std::move(build_result));
        },
        std::move(session), std::move(context),
        std::move(compute_resource_info), context_device, is_xnnpack_enabled,
        std::move(webgpu_resources), std::move(callback), std::move(*result)));
    return;
  }

  // In incognito mode (or when no weights file session is used), weights are
  // written directly into an anonymous temporary in-memory file during graph
  // building without a backing disk session IPC. We skip `session->Finalize`
  // and proceed directly to compute resource creation.
  DispatchCreateComputeResources(
      std::move(context), std::move(compute_resource_info), context_device,
      is_xnnpack_enabled, std::move(webgpu_resources), std::move(callback),
      std::move(*result));
}

// static
void GraphImplLiteRt::DispatchCreateComputeResources(
    base::WeakPtr<WebNNContextImpl> context,
    ComputeResourceInfo compute_resource_info,
    mojom::Device context_device,
    bool is_xnnpack_enabled,
    scoped_refptr<SharedWebGpuResources> webgpu_resources,
    WebNNContextImpl::CreateGraphImplCallback callback,
    tflite::GraphBuilderTflite::Result build_result) {
  // For WebGPU execution in renderer, Dawn Wire client objects (`wgpu_device`,
  // `wgpu_queue`) have strict single-thread affinity and must be accessed
  // on the context's owning task runner (the sequence where the Dawn device
  // and ContextImplLiteRt live).
  // For CPU/NPU execution, compute resources and compilation do not depend on
  // Dawn and can safely run on the asynchronous worker ThreadPool to avoid
  // blocking the context sequence.
  // TODO(crbug.com/524317888): Remove the background task runner for non-GPU
  // cases so a single task runner is used for the entire MLContext. Once all
  // graph compilation and execution in `MLContext` is unified onto
  // `owning_task_runner`, `ContextImplLiteRt` can own a single
  // `::litert::Environment` and `WebGpuContextProperties` directly (removing
  // `SharedWebGpuResources`).
  scoped_refptr<base::TaskRunner> compute_task_runner =
      webgpu_resources ? context->owning_task_runner()
                       : base::ThreadPool::CreateTaskRunner(
                             {base::TaskPriority::USER_BLOCKING,
                              base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN,
                              base::MayBlock()});

  compute_task_runner->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&GraphImplLiteRt::CreateComputeResources, context_device,
                     is_xnnpack_enabled, std::move(webgpu_resources),
                     std::move(build_result)),
      base::BindOnce(&GraphImplLiteRt::DidCreateAndBuild, std::move(context),
                     std::move(compute_resource_info), std::move(callback)));
}

// static
base::expected<std::unique_ptr<GraphImplLiteRt::ComputeResources>,
               mojom::ErrorPtr>
GraphImplLiteRt::CreateComputeResources(
    mojom::Device context_device,
    bool is_xnnpack_enabled,
    scoped_refptr<SharedWebGpuResources> webgpu_resources,
    tflite::GraphBuilderTflite::Result result) {
  SCOPED_UMA_HISTOGRAM_TIMER("WebNN.LiteRT.TimingMs.ModelLoad");

  ASSIGN_OR_RETURN(
      std::unique_ptr<ComputeResources> compute_resources,
      ComputeResources::Create(context_device, is_xnnpack_enabled,
                               std::move(webgpu_resources), std::move(result)));
  return compute_resources;
}

void GraphImplLiteRt::DidCreateAndBuild(
    base::WeakPtr<WebNNContextImpl> context,
    ComputeResourceInfo compute_resource_info,
    WebNNContextImpl::CreateGraphImplCallback callback,
    base::expected<std::unique_ptr<ComputeResources>, mojom::ErrorPtr>
        compute_resources) {
  if (!context) {
    return;
  }

  if (!compute_resources.has_value()) {
    std::move(callback).Run(
        base::unexpected(std::move(compute_resources.error())));
    return;
  }

  auto devices = std::move((*compute_resources)->devices);
  auto cpu_shared_tensor_indices =
      std::move((*compute_resources)->cpu_shared_tensor_indices);
  std::move(callback).Run(base::MakeRefCounted<GraphImplLiteRt>(
      std::move(compute_resource_info), std::move(*compute_resources), *context,
      std::move(devices), std::move(cpu_shared_tensor_indices)));
}

GraphImplLiteRt::~GraphImplLiteRt() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

GraphImplLiteRt::GraphImplLiteRt(
    ComputeResourceInfo compute_resource_info,
    std::unique_ptr<ComputeResources> compute_resources,
    WebNNContextImpl& context,
    std::vector<mojom::Device> devices,
    base::flat_set<int> cpu_shared_tensor_indices)
    : WebNNGraphImpl(context,
                     std::move(compute_resource_info),
                     std::move(devices)),
      cpu_shared_tensor_indices_(std::move(cpu_shared_tensor_indices)),
      compute_resources_(std::move(compute_resources)) {}

void GraphImplLiteRt::DispatchImpl(
    base::flat_map<std::string, scoped_refptr<WebNNTensorImpl>> named_inputs,
    base::flat_map<std::string, scoped_refptr<WebNNTensorImpl>> named_outputs) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ScopedTrace scoped_trace("GraphImplLiteRt::DispatchImpl");

  // A tensor bound to an input or output that a CPU-run node also uses is
  // moved to host memory (see ComputeResources::Create) before the dispatch, so
  // that LiteRT never locks its WebGPU buffer, once per tensor. An input keeps
  // its bytes, so the move blocks until the tensor has been read back; if a
  // readback fails the dispatch is skipped rather than binding the WebGPU
  // buffer there. An output gets a new host buffer without a readback, since
  // the dispatch overwrites it.
  if (!cpu_shared_tensor_indices_.empty()) {
    for (const auto& [name, descriptor] :
         compute_resources_->input_name_to_descriptor) {
      if (cpu_shared_tensor_indices_.contains(descriptor.tensor_index) &&
          !static_cast<tflite::TensorImplTflite*>(named_inputs.at(name).get())
               ->MoveToHostMemory()) {
        // TODO(crbug.com/594839312): Report a failed dispatch to the page,
        // here and when Run() fails in DoDispatch().
        LOG(ERROR) << "[WebNN] Failed to move an input tensor to host memory; "
                      "skipping the dispatch.";
        return;
      }
    }
    for (const auto& [name, descriptor] :
         compute_resources_->output_name_to_descriptor) {
      if (cpu_shared_tensor_indices_.contains(descriptor.tensor_index)) {
        static_cast<tflite::TensorImplTflite*>(named_outputs.at(name).get())
            ->ReplaceWithHostMemory();
      }
    }
  }

  compute_resources_->DoDispatch(std::move(named_inputs),
                                 std::move(named_outputs),
                                 std::move(scoped_trace));
}

}  // namespace webnn::litert
