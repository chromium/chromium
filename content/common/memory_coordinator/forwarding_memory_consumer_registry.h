// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_COMMON_MEMORY_COORDINATOR_FORWARDING_MEMORY_CONSUMER_REGISTRY_H_
#define CONTENT_COMMON_MEMORY_COORDINATOR_FORWARDING_MEMORY_CONSUMER_REGISTRY_H_

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <string_view>

#include "base/memory_coordinator/memory_consumer_registry.h"
#include "base/memory_coordinator/traits.h"
#include "content/common/content_export.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"

namespace base {
class AsyncMemoryConsumerRegistration;
class MemoryConsumer;
}  // namespace base

namespace content {

// A MemoryConsumerRegistry for an important thread that is not the main thread
// of its process, such as the renderer or utility main thread in
// --single-process mode.
//
// Consumers living on that thread can register synchronously with this
// registry, exactly like they would on the main thread. Under the hood, each
// consumer is registered asynchronously with the registry of the main thread,
// using an AsyncMemoryConsumerRegistration. Thus, the asynchronous part is
// transparent from the point of view of the consumers.
//
// Note that unlike a synchronous registration on the main thread, the initial
// memory limit of the consumer is received asynchronously, via
// OnUpdateMemoryLimit(). This is fine because consumers must already query
// `memory_limit()` in their constructor and correctly handle limit updates.
//
// Must be created after the FeatureList is initialized, and installed on its
// thread using base::ScopedMemoryConsumerRegistry.
class CONTENT_EXPORT ForwardingMemoryConsumerRegistry
    : public base::MemoryConsumerRegistry {
 public:
  ForwardingMemoryConsumerRegistry();

  ForwardingMemoryConsumerRegistry(const ForwardingMemoryConsumerRegistry&) =
      delete;
  ForwardingMemoryConsumerRegistry& operator=(
      const ForwardingMemoryConsumerRegistry&) = delete;

  ~ForwardingMemoryConsumerRegistry() override;

  // Returns the number of registered consumers.
  size_t size_for_testing() const { return registrations_.size(); }

 private:
  // base::MemoryConsumerRegistry:
  void OnMemoryConsumerAdded(uint32_t consumer_id,
                             std::string_view consumer_name,
                             base::MemoryConsumerTraits traits,
                             base::MemoryConsumer* consumer) override;
  void OnMemoryConsumerRemoved(uint32_t consumer_id,
                               base::MemoryConsumer* consumer) override;

  // The asynchronous registration of each consumer with the registry of the
  // main thread. The key is only used for lookups and is never dereferenced.
  absl::flat_hash_map<const base::MemoryConsumer*,
                      std::unique_ptr<base::AsyncMemoryConsumerRegistration>>
      registrations_;
};

}  // namespace content

#endif  // CONTENT_COMMON_MEMORY_COORDINATOR_FORWARDING_MEMORY_CONSUMER_REGISTRY_H_
