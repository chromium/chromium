// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/common/memory_coordinator/forwarding_memory_consumer_registry.h"

#include "base/check.h"
#include "base/check_op.h"
#include "base/memory_coordinator/async_memory_consumer_registration.h"
#include "base/memory_coordinator/memory_consumer.h"
#include "base/sequence_checker.h"

namespace content {

ForwardingMemoryConsumerRegistry::ForwardingMemoryConsumerRegistry() {
  // The FeatureList is always initialized before this registry is created.
  OnFeatureListInitialized();
}

ForwardingMemoryConsumerRegistry::~ForwardingMemoryConsumerRegistry() {
  // Unregisters all the remaining consumers, which also destroys their
  // asynchronous registrations.
  NotifyDestruction();
  CHECK(registrations_.empty());
}

void ForwardingMemoryConsumerRegistry::OnMemoryConsumerAdded(
    uint32_t consumer_id,
    std::string_view consumer_name,
    base::MemoryConsumerTraits traits,
    base::MemoryConsumer* consumer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // `traits` are intentionally forwarded unchanged (even if `execution_type` is
  // `kSynchronous` while forwarding is asynchronous): overriding it could
  // violate the invariant that all consumers with the same ID share identical
  // traits (e.g. if the same consumer also registers on the browser main thread
  // in --single-process mode), and forwarding is only used in --single-process.
  //
  // The unregistration check is already enforced by this registry, against the
  // lifetime of the current thread. The forwarded registration must not
  // additionally enforce it against the lifetime of the main thread's registry,
  // which may be destroyed before the current thread is torn down.
  auto [it, inserted] = registrations_.try_emplace(
      consumer,
      std::make_unique<base::AsyncMemoryConsumerRegistration>(
          consumer_name, traits, consumer,
          base::AsyncMemoryConsumerRegistration::CheckUnregister::kDisabled));
  CHECK(inserted);
}

void ForwardingMemoryConsumerRegistry::OnMemoryConsumerRemoved(
    uint32_t consumer_id,
    base::MemoryConsumer* consumer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  size_t removed = registrations_.erase(consumer);
  CHECK_EQ(removed, 1u);
}

}  // namespace content
