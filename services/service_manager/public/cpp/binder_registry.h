// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_SERVICE_MANAGER_PUBLIC_CPP_BINDER_REGISTRY_H_
#define SERVICES_SERVICE_MANAGER_PUBLIC_CPP_BINDER_REGISTRY_H_

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>

#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/task/sequenced_task_runner.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "services/service_manager/public/cpp/export.h"
#include "services/service_manager/public/cpp/interface_binder.h"

namespace service_manager {

// (DEPRECATED) Prefer mojo::BinderMap instead.
template <typename... BinderArgs>
class BinderRegistryWithArgs {
 public:
  using Binder = base::RepeatingCallback<
      void(const std::string&, mojo::ScopedMessagePipeHandle, BinderArgs...)>;

  BinderRegistryWithArgs() {}

  BinderRegistryWithArgs(const BinderRegistryWithArgs&) = delete;
  BinderRegistryWithArgs& operator=(const BinderRegistryWithArgs&) = delete;

  ~BinderRegistryWithArgs() = default;

  template <typename Interface>
  void AddInterface(
      const base::RepeatingCallback<void(mojo::PendingReceiver<Interface>,
                                         BinderArgs...)>& callback,
      const scoped_refptr<base::SequencedTaskRunner>& task_runner = nullptr) {
    SetInterfaceBinder(
        Interface::Name_,
        std::make_unique<CallbackBinder<Interface, BinderArgs...>>(
            callback, task_runner));
  }
  void AddInterface(
      std::string_view interface_name,
      const base::RepeatingCallback<void(mojo::ScopedMessagePipeHandle,
                                         BinderArgs...)>& callback,
      const scoped_refptr<base::SequencedTaskRunner>& task_runner = nullptr) {
    SetInterfaceBinder(interface_name,
                       std::make_unique<GenericCallbackBinder<BinderArgs...>>(
                           callback, task_runner));
  }
  void AddInterface(
      std::string_view interface_name,
      const Binder& callback,
      const scoped_refptr<base::SequencedTaskRunner>& task_runner = nullptr) {
    SetInterfaceBinder(interface_name,
                       std::make_unique<GenericCallbackBinder<BinderArgs...>>(
                           callback, task_runner));
  }

  // Removes the specified interface from the registry. This has no effect on
  // bindings already completed.
  template <typename Interface>
  void RemoveInterface() {
    RemoveInterface(Interface::Name_);
  }
  void RemoveInterface(std::string_view interface_name) {
    auto it = binders_.find(interface_name);
    if (it != binders_.end()) {
      binders_.erase(it);
    }
  }

  // Removes all the binders from the registry.
  void clear() { binders_.clear(); }

  // Returns true if an InterfaceBinder is registered for |interface_name|.
  bool CanBindInterface(std::string_view interface_name) const {
    auto it = binders_.find(interface_name);
    return it != binders_.end();
  }

  // Completes binding the request for |interface_name| on |interface_pipe|, by
  // invoking the corresponding InterfaceBinder.
  void BindInterface(std::string_view interface_name,
                     mojo::ScopedMessagePipeHandle interface_pipe,
                     BinderArgs... args) {
    auto it = binders_.find(interface_name);
    if (it != binders_.end()) {
      it->second->BindInterface(it->first, std::move(interface_pipe), args...);
    } else {
#if DCHECK_IS_ON()
      // While it would not be correct to assert that this never happens (e.g.
      // a compromised process may request invalid interfaces), we do want to
      // effectively treat all occurrences of this branch in production code as
      // bugs that must be fixed. This allows such bugs to be caught in testing
      // rather than relying on easily overlooked log messages.
      NOTREACHED() << "Failed to locate a binder for interface \""
                   << interface_name << "\". You probably need to register "
                   << "a binder for this interface in the BinderRegistry which "
                   << "is triggering this assertion.";
#else
      LOG(ERROR) << "Failed to locate a binder for interface \""
                 << interface_name << "\".";
#endif
    }
  }

  // Attempts to bind a request for |interface_name| on |interface_pipe|.
  // If the request can be bound, |interface_pipe| is taken and this function
  // returns true. If the request cannot be bound, |interface_pipe| is
  // unmodified and this function returns false.
  bool TryBindInterface(std::string_view interface_name,
                        mojo::ScopedMessagePipeHandle* interface_pipe,
                        BinderArgs... args) {
    bool can_bind = CanBindInterface(interface_name);
    if (can_bind) {
      BindInterface(interface_name, std::move(*interface_pipe), args...);
    }
    return can_bind;
  }

  base::WeakPtr<BinderRegistryWithArgs> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

  void GetInterfacesForTesting(std::vector<std::string>& out) {
    for (const auto& [key, _] : binders_) {
      out.push_back(key);
    }
  }

 private:
  using InterfaceNameToBinderMap =
      std::map<std::string,
               std::unique_ptr<InterfaceBinder<BinderArgs...>>,
               std::less<>>;

  // Adds |binder| to the internal map.
  void SetInterfaceBinder(
      std::string_view interface_name,
      std::unique_ptr<InterfaceBinder<BinderArgs...>> binder) {
    binders_.insert_or_assign(std::string(interface_name), std::move(binder));
  }

  InterfaceNameToBinderMap binders_;

  base::WeakPtrFactory<BinderRegistryWithArgs> weak_factory_{this};
};

using BinderRegistry = BinderRegistryWithArgs<>;

}  // namespace service_manager

#endif  // SERVICES_SERVICE_MANAGER_PUBLIC_CPP_BINDER_REGISTRY_H_
