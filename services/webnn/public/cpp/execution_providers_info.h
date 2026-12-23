// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_WEBNN_PUBLIC_CPP_EXECUTION_PROVIDERS_INFO_H_
#define SERVICES_WEBNN_PUBLIC_CPP_EXECUTION_PROVIDERS_INFO_H_

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string_view>

#include "base/containers/fixed_flat_map.h"
#include "base/memory/raw_span.h"
#include "base/strings/cstring_view.h"
#include "services/webnn/public/cpp/package_version.h"
#include "services/webnn/public/mojom/webnn_device.mojom.h"

namespace webnn {

// Specifies if an execution provider supports offline compilation and the
// related information needed for offline compilation.
struct OfflineCompilationSupport {
  // The supported device type.
  mojom::Device device_type;
  // Supported device IDs corresponding to the device type. An empty span means
  // all device IDs of `device_type` are supported.
  base::raw_span<const uint32_t> device_ids;
};

namespace internal {

inline constexpr OfflineCompilationSupport kOpenVINOOfflineCompilation[] = {
    {
        .device_type = mojom::Device::kNpu,
        .device_ids =
            (const uint32_t[]){
                0x643E,  // Lunarlake
                0xB03E,  // Pantherlake
                0xFD3E,  // Wildcatlake
            },
    },
};

// The WebGPU EP is vendor-agnostic and backs a generic virtual GPU device, so
// it supports offline compilation for any GPU regardless of device ID. The
// default empty `device_ids` span expresses that "any device ID" support.
// Combined with the EP-level `vendor_id` of 0, this represents a
// vendor-agnostic generic virtual device, which is only registered when the
// environment is created with "allow_virtual_devices" enabled; device matching
// in the sandboxed Compiler process then resolves the target to that virtual
// device.
inline constexpr OfflineCompilationSupport kWebGpuOfflineCompilation[] = {
    {
        .device_type = mojom::Device::kGpu,
    },
};

inline constexpr OfflineCompilationSupport kNvTensorRTRTXOfflineCompilation[] =
    {
        {
            // The TensorRT-RTX EP only enumerates NVIDIA GPUs, so every GPU
            // device it exposes is supported. An empty `device_ids` span means
            // all device IDs for this device type qualify.
            .device_type = mojom::Device::kGpu,
        },
};

}  // namespace internal

inline constexpr std::string_view kCPUExecutionProvider =
    "CPUExecutionProvider";
inline constexpr std::string_view kDmlExecutionProvider =
    "DmlExecutionProvider";
inline constexpr std::string_view kMIGraphXExecutionProvider =
    "MIGraphXExecutionProvider";
inline constexpr std::string_view kNvTensorRTRTXExecutionProvider =
    "NvTensorRTRTXExecutionProvider";
inline constexpr std::string_view kOpenVINOExecutionProvider =
    "OpenVINOExecutionProvider";
inline constexpr std::string_view kQNNExecutionProvider =
    "QNNExecutionProvider";
inline constexpr std::string_view kVitisAIExecutionProvider =
    "VitisAIExecutionProvider";
inline constexpr std::string_view kWebGpuExecutionProvider =
    "WebGpuExecutionProvider";

// Describes the workarounds needed for execution provider limitations.
// TODO(crbug.com/428740146): Remove this struct once all the execution
// providers fix these issues.
struct EpWorkarounds {
  // TODO(crbug.com/429253567): Specify the minimum package version that
  // supports these features without requiring workarounds.

  // By default ONNX Resize op supports any axes, but some EPs may only support
  // NCHW layout. `ContextProperties.resample_2d_axes` will be updated to
  // respect this limit.
  bool resample2d_limit_to_nchw = false;

  // By default ONNX Gather/GatherElements/GatherND/ScatterElements/ScatterND
  // ops support negative indices (indexing from the end of an axis), but some
  // EPs do not support them. When set, the graph builder shifts negative
  // indices to their equivalent non-negative value.
  bool gather_scatter_indices_require_nonnegative = false;

  // Some EPs mishandle a grouped ConvTranspose whose groups equals the input
  // channel count (one input channel per group) when a group has more than one
  // output channel, i.e. a depthwise ConvTranspose with a depth multiplier
  // greater than 1. When set, the graph builder rejects such a ConvTranspose
  // with a NotSupportedError.
  bool conv_transpose2d_depthwise_multiplier_unsupported = false;

  // ONNX ConvTranspose `pads` crop the full transposed convolution output, so
  // they may be larger than the effective filter extent, i.e.
  // (filter_size - 1) * dilation at the beginning and
  // (filter_size - 1) * dilation + output_padding at the end. Some EPs
  // mishandle such pads. When set, the graph builder rejects such a
  // ConvTranspose with a NotSupportedError.
  bool conv_transpose2d_padding_beyond_filter_extent_unsupported = false;

  // The maximum supported effective (dilated) kernel size, i.e.
  // `(filter_size - 1) * dilation + 1`, of a 1-D conv2d or convTranspose2d
  // kernel, whose filter height or width is 1, with one input channel per
  // group, or `std::nullopt` if unlimited. When set, the graph builder rejects
  // such a conv2d or convTranspose2d whose effective kernel size exceeds it
  // with a NotSupportedError.
  std::optional<uint32_t> conv2d_max_single_channel_1d_kernel_size;

  // The OpenVINO NPU compiler mishandles an ONNX Not node whose input is
  // computed only from constants. When set, the graph builder rejects a
  // logicalNot or notEqual whose inputs are all computed only from constants.
  // This is a conservative workaround: it rejects all constant-only
  // logicalNot/notEqual, which is broader than the precise condition the
  // compiler mishandles (for constants whose storage type differs from their
  // element type).
  // TODO(crbug.com/597875120): Remove once the OpenVINO NPU compiler fix ships.
  bool logical_not_constant_input_unsupported = false;

  // The OpenVINO NPU compiler does not correctly handle some conv2d, pool2d,
  // reduce and pow operations whose inputs are computed only from constants.
  // When set, the graph builder rejects such a conv2d, pool2d, reduce, or pow
  // with a broadcast base.
  // TODO(crbug.com/597052927): Remove once the OpenVINO NPU compiler fix ships.
  bool constant_only_ops_unsupported = false;

  // Whether the EP may report the NPU driver version in legacy concatenated
  // format (e.g., "1004404") instead of 4-part dot-separated format. This is
  // a per-EP reporting format statement queried directly by
  // IsNpuDriverVersionBlocked(), so it is intentionally not merged in
  // operator|=.
  bool npu_concatenated_driver_version = false;

  EpWorkarounds& operator|=(const EpWorkarounds& other) {
    resample2d_limit_to_nchw |= other.resample2d_limit_to_nchw;
    gather_scatter_indices_require_nonnegative |=
        other.gather_scatter_indices_require_nonnegative;
    conv_transpose2d_depthwise_multiplier_unsupported |=
        other.conv_transpose2d_depthwise_multiplier_unsupported;
    conv_transpose2d_padding_beyond_filter_extent_unsupported |=
        other.conv_transpose2d_padding_beyond_filter_extent_unsupported;
    if (other.conv2d_max_single_channel_1d_kernel_size.has_value()) {
      conv2d_max_single_channel_1d_kernel_size =
          conv2d_max_single_channel_1d_kernel_size.has_value()
              ? std::min(*conv2d_max_single_channel_1d_kernel_size,
                         *other.conv2d_max_single_channel_1d_kernel_size)
              : *other.conv2d_max_single_channel_1d_kernel_size;
    }
    logical_not_constant_input_unsupported |=
        other.logical_not_constant_input_unsupported;
    constant_only_ops_unsupported |= other.constant_only_ops_unsupported;
    return *this;
  }
};

// The shape of the model produced by compiling a graph for an execution
// provider.
enum class CompiledModelFormat {
  // Not declared. A static_assert below requires every enabled EP to declare
  // one of the others, so that enabling an EP cannot silently skip validation
  // of its compiled model.
  kNone,
  // The compiled result is wrapped in a single EPContext node (the ORT
  // EPContext contract). The GPU process validates the structure of the
  // compiled model from the (sandboxed, possibly compromised) Compiler process
  // before handing it to ORT: it must be just a wrapper carrying at most one
  // node, which must be an EPContext node.
  kEpContext,
  // The compiled result is an ordinary ONNX model, which has no such invariant
  // to check and is loaded as produced.
  kFullGraph,
};

// A key-value pair for session configuration needed by some execution
// providers.
struct SessionConfigEntry {
  base::cstring_view key;
  base::cstring_view value;
};

struct EpInfo {
  PackageVersion min_package_version;
  // Represents the vendor id of the hardware device used by the execution
  // provider.
  uint32_t vendor_id;
  // Controls whether the execution provider is enabled or not. Disabled
  // execution providers can be enabled all at once via the
  // --webnn-ort-ignore-ep-blocklist command line switch.
  bool enabled;
  EpWorkarounds workarounds;
  base::raw_span<const SessionConfigEntry> config_entries;
  // The minimum driver versions required by the NPU device for this EP to work.
  // Empty value means no version check is needed (default allow).
  std::string_view min_npu_driver_version;
  // Optional session config key for dumping models. When set,
  // `SetOptimizedModelFilePath` is not used; instead, the dump path is passed
  // via this config entry. Empty value means the EP uses the default
  // `SetOptimizedModelFilePath` approach.
  base::cstring_view model_dump_config_key;
  // Environment config keys naming the device this EP must compile for,
  // supplying what it would otherwise query from a driver the Compiler process
  // cannot reach. They go on the environment rather than into provider options
  // because the EP reads them while enumerating devices, before any session
  // exists. Values are opaque to WebNN. Empty for an EP that resolves the
  // target from the hardware it runs on.
  //
  // Both are spelled without the "ep_factory.<ep_name>." prefix ORT reserves
  // for entries addressed to a particular execution provider, and must be set
  // together: an architecture without a device to attribute it to, or a device
  // without the architecture that decides what gets built, is not useful.
  base::cstring_view target_architecture_env_config_key;
  // Key whose value is the PCI device id from
  // `OrtApi::HardwareDevice_DeviceId()`, written as a hexadecimal string.
  base::cstring_view hardware_device_id_env_config_key;
  // The format of the model produced by compiling a graph for this EP. This is
  // an EP-level trait: it is uniform across the EP's devices.
  CompiledModelFormat compiled_model_format = CompiledModelFormat::kNone;
  // The information of offline compilation support.
  base::raw_span<const OfflineCompilationSupport> offline_compilation_support;
};

// The listed EPs must match the names of the histogram variants
// WebNNOrtExecutionProvider in
// tools/metrics/histograms/metadata/webnn/histograms.xml.
inline constexpr auto kKnownEPs = base::MakeFixedFlatMap<std::string_view,
                                                         EpInfo>({
    // AMD
    {
        kMIGraphXExecutionProvider,
        {
            .min_package_version =
                {
                    .major = 1,
                    .minor = 8,
                    .build = 53,
                    .revision = 0,
                },
            .vendor_id = 0x1002,
            .enabled = false,
        },
    },
    // NVidia
    {
        kNvTensorRTRTXExecutionProvider,
        {
            .min_package_version =
                {
                    .major = 0,
                    .minor = 0,
                    .build = 26,
                    .revision = 0,
                },
            .vendor_id = 0x10de,
            // Kept disabled until the EP can compile inside the
            // Win32k-locked-down Compiler process. `min_package_version` must
            // be raised to the first package that does before enabling.
            .enabled = false,
            .target_architecture_env_config_key = "nv_target_sm",
            .hardware_device_id_env_config_key = "nv_hardware_device_id",
            .offline_compilation_support =
                internal::kNvTensorRTRTXOfflineCompilation,
        },
    },
    // Intel
    {
        kOpenVINOExecutionProvider,
        {
            .min_package_version =
                {
                    .major = 2,
                    .minor = 1080,
                    .build = 97,
                    .revision = 0,
                },
            .vendor_id = 0x8086,
            .enabled = true,
            .workarounds =
                {
                    .resample2d_limit_to_nchw = true,
                    .gather_scatter_indices_require_nonnegative = true,
                    .conv_transpose2d_depthwise_multiplier_unsupported = true,
                    .conv_transpose2d_padding_beyond_filter_extent_unsupported =
                        true,
                    // The smallest maximum kernel size across Intel NPU
                    // generations.
                    .conv2d_max_single_channel_1d_kernel_size = 11u,
                    .logical_not_constant_input_unsupported = true,
                    .constant_only_ops_unsupported = true,
                    // The OpenVINO EP currently reports NPU driver versions in
                    // legacy concatenated format (e.g., "1004404").
                    .npu_concatenated_driver_version = true,
                },
            // OpenVINO EP configuration. Keys and values must align with the
            // ORT OpenVINO EP implementation. See:
            // https://github.com/microsoft/onnxruntime/blob/f46113d7b11af3fa0b3918029e442c3a14265522/onnxruntime/core/providers/openvino/openvino_provider_factory.cc#L459
            // and
            // https://onnxruntime.ai/docs/execution-providers/OpenVINO-ExecutionProvider.html#summary-of-options.
            //
            // To get more accurate inference results, WebNN requires the
            // accuracy execution mode on OpenVINO GPU/NPU to avoid lowering the
            // execution accuracy for performance reasons, maintain original
            // model precision (f32→f32, f16→f16) and disable dynamic
            // quantization. See:
            // https://docs.openvino.ai/2025/openvino-workflow/running-inference/optimize-inference/precision-control.html.
            //
            // On OpenVINO GPU, the default `fp16` precision specified by
            // `INFERENCE_PRECISION_HINT` can override the `ACCURACY` mode set
            // by `EXECUTION_MODE_HINT`. To improve robustness and ensure
            // accurate inference results, we explicitly set
            // `INFERENCE_PRECISION_HINT` to `dynamic`.
            //
            // On OpenVINO NPU, `NPU_USE_NPUW` and `NPU_ALLOW_BYTECODE` are set
            // to `NO` to restrict compiled blob import to native ELF blobs, so
            // a forged blob is refused at import. These options require
            // OpenVINO EP 1.8.0 (package version 2.1080.97.0) or later, which
            // `min_package_version` guarantees:
            //   - `NPU_USE_NPUW: NO` refuses NPUW blobs before they reach the
            //     NPUW deserializers.
            //   - `NPU_ALLOW_BYTECODE: NO` refuses blobs whose metadata
            //     declares a bytecode payload, which a host VM runtime would
            //     run on the CPU in the GPU process; an ELF blob is parsed by
            //     the NPU driver and runs on the NPU.
            //
            // Without `NPU_COMPILER_DYNAMIC_QUANTIZATION`, the NPU compiler
            // converts quantized weights that are graph inputs to fp16 with a
            // shave kernel at every inference, writing a full fp16 copy to
            // memory. With it, the matmul and convolution units read the
            // quantized weights directly. It does not quantize activations, so
            // it does not conflict with `ACCURACY`.
            .config_entries =
                (const SessionConfigEntry[]){
                    {.key = "ep.openvinoexecutionprovider.load_config",
                     .value = R"({
                            "GPU": {
                                "EXECUTION_MODE_HINT": "ACCURACY",
                                "INFERENCE_PRECISION_HINT": "dynamic"
                            },
                            "NPU": {
                                "EXECUTION_MODE_HINT": "ACCURACY",
                                "NPU_USE_NPUW": "NO",
                                "NPU_ALLOW_BYTECODE": "NO",
                                "NPU_COMPILER_DYNAMIC_QUANTIZATION": "YES"
                            }
                        })"},
                },
            // The minimum NPU driver version in 4-part dot-separated format.
            .min_npu_driver_version = "32.0.100.4404",
            // `SetOptimizedModelFilePath` does not work for the OpenVINO EP.
            // Dump models via its own session config entry.
            .model_dump_config_key =
                "ep.openvinoexecutionprovider.dump_subgraphs",
            .compiled_model_format = CompiledModelFormat::kEpContext,
            .offline_compilation_support =
                internal::kOpenVINOOfflineCompilation,
        },
    },
    // Qualcomm
    {
        kQNNExecutionProvider,
        {
            .min_package_version =
                {
                    .major = 2,
                    .minor = 2420,
                    .build = 40,
                    .revision = 0,
                },
            .vendor_id = 0x4d4f4351,
            .enabled = false,
        },
    },
    // AMD
    {
        kVitisAIExecutionProvider,
        {
            .min_package_version =
                {
                    .major = 1,
                    .minor = 8,
                    .build = 57,
                    .revision = 0,
                },
            .vendor_id = 0x1022,
            .enabled = false,
        },
    },
    {
        kWebGpuExecutionProvider,
        {
            .min_package_version =
                {
                    .major = 0,
                    .minor = 6,
                    .build = 0,
                    .revision = 0,
                },
            // The WebGPU EP is vendor-agnostic, so the vendor ID is set to 0
            // to match ORT's convention.
            // https://github.com/microsoft/onnxruntime/blob/a91b0b4/onnxruntime/core/providers/webgpu/ep/factory.cc#L66
            .vendor_id = 0,
            .enabled = true,
            // The WebGPU EP does not enable int64 ops by default. WebNN
            // requires int64 support, so enable it explicitly. Key and value
            // must align with the ORT WebGPU EP implementation. See:
            // https://github.com/microsoft/onnxruntime/blob/47faa11b035d53c49f3f93e815d004e616d360ca/onnxruntime/core/providers/webgpu/webgpu_provider_options.h#L18
            //
            // The WebGPU EP disables robust buffer access by default in
            // release builds (for performance). Enable it explicitly so
            // out-of-bounds accesses in generated shaders are
            // clamped/bounds-checked by the WebGPU runtime instead of reading
            // or writing arbitrary GPU memory. WebNN runs untrusted web
            // content, so this is enabled to harden Chrome's security. Key and
            // value must align with the ORT WebGPU EP implementation. See:
            // https://github.com/microsoft/onnxruntime/blob/4576ea193c1c322115d2a75bb88026310add77c0/onnxruntime/core/providers/webgpu/webgpu_provider_options.h#L37
            .config_entries =
                (const SessionConfigEntry[]){
                    {.key = "ep.webgpuexecutionprovider.enableInt64",
                     .value = "1"},
                    {.key = "ep.webgpuexecutionprovider.enableRobustness",
                     .value = "1"},
                },
            .compiled_model_format = CompiledModelFormat::kFullGraph,
            .offline_compilation_support = internal::kWebGpuOfflineCompilation,
        },
    },
});

static_assert(
    std::ranges::none_of(kKnownEPs,
                         [](const auto& entry) {
                           return entry.second.enabled &&
                                  entry.second.compiled_model_format ==
                                      CompiledModelFormat::kNone;
                         }),
    "Every enabled EP must declare its compiled model format.");

// Returns the format of the model produced by compiling a graph for `ep_name`,
// or `CompiledModelFormat::kNone` for an unknown EP.
inline CompiledModelFormat EpCompiledModelFormat(std::string_view ep_name) {
  auto it = kKnownEPs.find(ep_name);
  return it != kKnownEPs.end() ? it->second.compiled_model_format
                               : CompiledModelFormat::kNone;
}

// Returns the workarounds of the execution provider named `ep_name`, or the
// default (none) for an unknown execution provider.
inline EpWorkarounds GetEpWorkaroundsForEp(std::string_view ep_name) {
  const auto iter = kKnownEPs.find(ep_name);
  return iter != kKnownEPs.end() ? iter->second.workarounds : EpWorkarounds();
}

}  // namespace webnn

#endif  // SERVICES_WEBNN_PUBLIC_CPP_EXECUTION_PROVIDERS_INFO_H_
