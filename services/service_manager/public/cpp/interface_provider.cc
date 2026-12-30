// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/service_manager/public/cpp/interface_provider.h"

#include "base/task/sequenced_task_runner.h"

namespace service_manager {

InterfaceProvider::InterfaceProvider(
    scoped_refptr<base::SequencedTaskRunner> task_runner)
    : pending_receiver_(
          interface_provider_.BindNewPipeAndPassReceiver(task_runner)),
      task_runner_(std::move(task_runner)) {
  DCHECK(task_runner_);
}

InterfaceProvider::InterfaceProvider(
    mojo::PendingRemote<mojom::InterfaceProvider> interface_provider,
    scoped_refptr<base::SequencedTaskRunner> task_runner)
    : interface_provider_(std::move(interface_provider), task_runner),
      task_runner_(std::move(task_runner)) {
  DCHECK(task_runner_);
}

InterfaceProvider::~InterfaceProvider() = default;

void InterfaceProvider::Close() {
  if (pending_receiver_) {
    pending_receiver_.PassPipe().reset();
  }
  interface_provider_.reset();
}

void InterfaceProvider::Bind(
    mojo::PendingRemote<mojom::InterfaceProvider> interface_provider) {
  DCHECK(pending_receiver_ || !interface_provider_);
  if (pending_receiver_) {
    mojo::FusePipes(std::move(pending_receiver_),
                    std::move(interface_provider));
  } else {
    interface_provider_.Bind(std::move(interface_provider), task_runner_);
  }
}

void InterfaceProvider::SetConnectionLostClosure(
    base::OnceClosure connection_lost_closure) {
  interface_provider_.set_disconnect_handler(
      std::move(connection_lost_closure));
}

base::WeakPtr<InterfaceProvider> InterfaceProvider::GetWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

void InterfaceProvider::GetInterfaceByName(
    std::string_view name,
    mojo::ScopedMessagePipeHandle request_handle) {
  // Local binders can be registered via TestApi.
  auto it = binders_.find(name);
  if (it != binders_.end()) {
    it->second.Run(std::move(request_handle));
    return;
  }

  DCHECK(interface_provider_.is_bound());
  interface_provider_->GetInterface(std::string(name),
                                    std::move(request_handle));
}

void InterfaceProvider::SetBinderForName(
    std::string_view name,
    base::RepeatingCallback<void(mojo::ScopedMessagePipeHandle)> binder) {
  binders_.insert_or_assign(std::string(name), std::move(binder));
}

bool InterfaceProvider::HasBinderForName(std::string_view name) const {
  return binders_.contains(name);
}

void InterfaceProvider::ClearBinderForName(std::string_view name) {
  auto it = binders_.find(name);
  if (it != binders_.end()) {
    binders_.erase(it);
  }
}

void InterfaceProvider::ClearBinders() {
  binders_.clear();
}

}  // namespace service_manager
