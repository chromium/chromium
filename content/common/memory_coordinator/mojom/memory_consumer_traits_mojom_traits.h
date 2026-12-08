// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_COMMON_MEMORY_COORDINATOR_MOJOM_MEMORY_CONSUMER_TRAITS_MOJOM_TRAITS_H_
#define CONTENT_COMMON_MEMORY_COORDINATOR_MOJOM_MEMORY_CONSUMER_TRAITS_MOJOM_TRAITS_H_

#include <utility>

#include "base/memory_coordinator/traits.h"
#include "base/notreached.h"
#include "build/build_config.h"
#include "content/common/memory_coordinator/mojom/memory_coordinator.mojom-shared.h"
#include "mojo/public/cpp/bindings/enum_traits.h"
#include "mojo/public/cpp/bindings/struct_traits.h"

namespace mojo {

template <>
struct EnumTraits<content::mojom::MemoryType,
                  base::MemoryConsumerTraits::MemoryType> {
  static content::mojom::MemoryType ToMojom(
      base::MemoryConsumerTraits::MemoryType input) {
    switch (input) {
      case base::MemoryConsumerTraits::MemoryType::kNativeHeap:
        return content::mojom::MemoryType::kNativeHeap;
      case base::MemoryConsumerTraits::MemoryType::kV8Heap:
        return content::mojom::MemoryType::kV8Heap;
#if BUILDFLAG(IS_ANDROID)
      case base::MemoryConsumerTraits::MemoryType::kJavaHeap:
        return content::mojom::MemoryType::kJavaHeap;
#endif
      case base::MemoryConsumerTraits::MemoryType::kUnmanaged:
        NOTREACHED();
    }
    NOTREACHED();
  }

  static base::MemoryConsumerTraits::MemoryType FromMojom(
      content::mojom::MemoryType input) {
    switch (input) {
      case content::mojom::MemoryType::kNativeHeap:
        return base::MemoryConsumerTraits::MemoryType::kNativeHeap;
      case content::mojom::MemoryType::kV8Heap:
        return base::MemoryConsumerTraits::MemoryType::kV8Heap;
#if BUILDFLAG(IS_ANDROID)
      case content::mojom::MemoryType::kJavaHeap:
        return base::MemoryConsumerTraits::MemoryType::kJavaHeap;
#endif
    }
    NOTREACHED();
  }
};

template <>
struct StructTraits<content::mojom::MemoryConsumerTraitsDataView,
                    base::MemoryConsumerTraits> {
  template <class EnumType>
  static bool ConvertToEnum(uint8_t input, EnumType* out) {
    if (input < 0 || input > std::to_underlying(EnumType::kMaxValue)) {
      return false;
    }

    *out = static_cast<EnumType>(input);
    return true;
  }

  static uint8_t estimated_memory_usage(
      const base::MemoryConsumerTraits& input) {
    return std::to_underlying(input.estimated_memory_usage);
  }
  static uint8_t release_memory_data_access(
      const base::MemoryConsumerTraits& input) {
    return std::to_underlying(input.release_memory_data_access);
  }
  static uint8_t information_retention(
      const base::MemoryConsumerTraits& input) {
    return std::to_underlying(input.information_retention);
  }
  static uint8_t execution_type(const base::MemoryConsumerTraits& input) {
    return std::to_underlying(input.execution_type);
  }
  static uint8_t supports_memory_limit(
      const base::MemoryConsumerTraits& input) {
    return std::to_underlying(input.supports_memory_limit);
  }
  static uint8_t in_process(const base::MemoryConsumerTraits& input) {
    return std::to_underlying(input.in_process);
  }
  static uint8_t recreate_memory_cost(const base::MemoryConsumerTraits& input) {
    return std::to_underlying(input.recreate_memory_cost);
  }
  static uint8_t memory_type(const base::MemoryConsumerTraits& input) {
    return std::to_underlying(input.memory_type);
  }
  static uint8_t garbage_collects_v8_heap(
      const base::MemoryConsumerTraits& input) {
    return std::to_underlying(input.garbage_collects_v8_heap);
  }
  static uint8_t is_stateful(const base::MemoryConsumerTraits& input) {
    return std::to_underlying(input.is_stateful);
  }
  static uint8_t recovery_behavior(const base::MemoryConsumerTraits& input) {
    return std::to_underlying(input.recovery_behavior);
  }
  static uint8_t release_memory_cpu_cost(
      const base::MemoryConsumerTraits& input) {
    return std::to_underlying(input.release_memory_cpu_cost);
  }
  static uint8_t affected_by_backgrounding(
      const base::MemoryConsumerTraits& input) {
    return std::to_underlying(input.affected_by_backgrounding);
  }
  static uint8_t affected_by_memory_pressure(
      const base::MemoryConsumerTraits& input) {
    return std::to_underlying(input.affected_by_memory_pressure);
  }
  static uint8_t consumer_type(const base::MemoryConsumerTraits& input) {
    return std::to_underlying(input.consumer_type);
  }

  static bool Read(content::mojom::MemoryConsumerTraitsDataView input,
                   base::MemoryConsumerTraits* output) {
    if (!(ConvertToEnum(input.consumer_type(), &output->consumer_type) &&
          ConvertToEnum(input.estimated_memory_usage(),
                        &output->estimated_memory_usage) &&
          ConvertToEnum(input.release_memory_data_access(),
                        &output->release_memory_data_access) &&
          ConvertToEnum(input.information_retention(),
                        &output->information_retention) &&
          ConvertToEnum(input.execution_type(), &output->execution_type) &&
          ConvertToEnum(input.supports_memory_limit(),
                        &output->supports_memory_limit) &&
          ConvertToEnum(input.in_process(), &output->in_process) &&
          ConvertToEnum(input.recreate_memory_cost(),
                        &output->recreate_memory_cost) &&
          ConvertToEnum(input.memory_type(), &output->memory_type) &&
          ConvertToEnum(input.garbage_collects_v8_heap(),
                        &output->garbage_collects_v8_heap) &&
          ConvertToEnum(input.is_stateful(), &output->is_stateful) &&
          ConvertToEnum(input.recovery_behavior(),
                        &output->recovery_behavior) &&
          ConvertToEnum(input.release_memory_cpu_cost(),
                        &output->release_memory_cpu_cost) &&
          ConvertToEnum(input.affected_by_backgrounding(),
                        &output->affected_by_backgrounding) &&
          ConvertToEnum(input.affected_by_memory_pressure(),
                        &output->affected_by_memory_pressure))) {
      return false;
    }

    // Reject consumers affected by neither memory pressure nor backgrounding.
    // This is CHECKed by the MemoryConsumerTraits constructors.
    if (output->affected_by_backgrounding ==
            base::MemoryConsumerTraits::AffectedByBackgrounding::kNo &&
        output->affected_by_memory_pressure ==
            base::MemoryConsumerTraits::AffectedByMemoryPressure::kNo) {
      return false;
    }
    return true;
  }
};

}  // namespace mojo

#endif  // CONTENT_COMMON_MEMORY_COORDINATOR_MOJOM_MEMORY_CONSUMER_TRAITS_MOJOM_TRAITS_H_
