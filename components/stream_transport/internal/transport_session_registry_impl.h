// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_STREAM_TRANSPORT_INTERNAL_TRANSPORT_SESSION_REGISTRY_IMPL_H_
#define COMPONENTS_STREAM_TRANSPORT_INTERNAL_TRANSPORT_SESSION_REGISTRY_IMPL_H_

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "components/stream_transport/internal/transport_session_impl.h"
#include "components/stream_transport/public/common.h"
#include "components/stream_transport/public/transport_session_registry.h"

namespace stream_transport {

class TransportChannel;

// Manages the lifecycle of active transport sessions. Owned by the
// TransportChannel.
class TransportSessionRegistryImpl : public TransportSessionRegistry {
 public:
  // Maximum length in bytes of a valid `session_id` accepted by
  // `CreateSession()`.
  static constexpr size_t kMaxSessionIdLength =
      stream_transport::kMaxSessionIdLength;

  // `on_downstream_message` and `resend_upstream_callback` are handed to every
  // session this registry creates.
  explicit TransportSessionRegistryImpl(
      base::WeakPtr<TransportChannel> channel,
      TransportSessionImpl::DownstreamMessageCallback on_downstream_message =
          TransportSessionImpl::DownstreamMessageCallback(),
      TransportSessionImpl::ResendUpstreamCallback resend_upstream_callback =
          TransportSessionImpl::ResendUpstreamCallback());
  TransportSessionRegistryImpl(
      base::WeakPtr<TransportChannel> channel,
      size_t max_concurrent_sessions,
      TransportSessionImpl::DownstreamMessageCallback on_downstream_message =
          TransportSessionImpl::DownstreamMessageCallback(),
      TransportSessionImpl::ResendUpstreamCallback resend_upstream_callback =
          TransportSessionImpl::ResendUpstreamCallback());
  ~TransportSessionRegistryImpl() override;

  TransportSessionRegistryImpl(const TransportSessionRegistryImpl&) = delete;
  TransportSessionRegistryImpl& operator=(const TransportSessionRegistryImpl&) =
      delete;

  // TransportSessionRegistry implementation.
  TransportSession* GetSession(std::string_view session_id) override;
  void AddObserver(Observer* observer) override;
  void RemoveObserver(Observer* observer) override;
  TransportSessionImpl* CreateSession(
      std::string_view session_id,
      InitIngressSource ingress_source) override;
  void DestroySession(std::string_view session_id) override;

  // Concrete methods for session lookup and management.
  bool CanCreateSession(std::string_view session_id);
  TransportSessionImpl* GetSessionImpl(std::string_view session_id);
  std::vector<TransportSessionImpl*> GetAllSessionImpls();

  // Evicts sessions that have been idle longer than the configured timeout.
  void EvictIdleSessions();

  // Clears all active sessions from the sessions_ map.
  void Clear();

  size_t max_concurrent_sessions() const { return max_concurrent_sessions_; }

  base::WeakPtr<TransportSessionRegistryImpl> GetWeakPtr();

 private:
  SEQUENCE_CHECKER(sequence_checker_);

  base::WeakPtr<TransportChannel> channel_;
  const size_t max_concurrent_sessions_;
  const TransportSessionImpl::DownstreamMessageCallback on_downstream_message_;
  const TransportSessionImpl::ResendUpstreamCallback resend_upstream_callback_;

  base::ObserverList<Observer> observers_ GUARDED_BY_CONTEXT(sequence_checker_);

  using SessionMap =
      base::flat_map<std::string,                            // Session ID
                     std::unique_ptr<TransportSessionImpl>,  // Session instance
                     std::less<>>;                           // comparator
  SessionMap sessions_ GUARDED_BY_CONTEXT(sequence_checker_);

  base::WeakPtrFactory<TransportSessionRegistryImpl> weak_ptr_factory_{this};
};

}  // namespace stream_transport

#endif  // COMPONENTS_STREAM_TRANSPORT_INTERNAL_TRANSPORT_SESSION_REGISTRY_IMPL_H_
