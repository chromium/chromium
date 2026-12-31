// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_SERVICE_MANAGER_PUBLIC_CPP_INTERFACE_BINDER_H_
#define SERVICES_SERVICE_MANAGER_PUBLIC_CPP_INTERFACE_BINDER_H_

#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/task/sequenced_task_runner.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/system/message_pipe.h"

namespace service_manager {

template <typename... BinderArgs>
void BindCallbackAdapter(
    const base::RepeatingCallback<void(mojo::ScopedMessagePipeHandle,
                                       BinderArgs...)>& callback,
    const std::string& interface_name,
    mojo::ScopedMessagePipeHandle handle,
    BinderArgs... args) {
  callback.Run(std::move(handle), args...);
}

template <typename Interface, typename... BinderArgs>
void BindPendingReceiverAdapter(
    const base::RepeatingCallback<void(mojo::PendingReceiver<Interface>,
                                       BinderArgs...)>& callback,
    const std::string& interface_name,
    mojo::ScopedMessagePipeHandle handle,
    BinderArgs... args) {
  callback.Run(mojo::PendingReceiver<Interface>(std::move(handle)), args...);
}

template <typename... BinderArgs>
class GenericCallbackBinder {
 public:
  using BindCallback = base::RepeatingCallback<
      void(const std::string&, mojo::ScopedMessagePipeHandle, BinderArgs...)>;

  GenericCallbackBinder(
      BindCallback callback,
      const scoped_refptr<base::SequencedTaskRunner>& task_runner)
      : callback_(std::move(callback)), task_runner_(task_runner) {}

  GenericCallbackBinder(const GenericCallbackBinder&) = delete;
  GenericCallbackBinder& operator=(const GenericCallbackBinder&) = delete;

  ~GenericCallbackBinder() = default;

  void BindInterface(const std::string& interface_name,
                     mojo::ScopedMessagePipeHandle handle,
                     BinderArgs... args) const {
    if (task_runner_) {
      task_runner_->PostTask(FROM_HERE,
                             base::BindOnce(callback_, interface_name,
                                            std::move(handle), args...));
      return;
    }
    callback_.Run(interface_name, std::move(handle), args...);
  }

 private:
  const BindCallback callback_;
  scoped_refptr<base::SequencedTaskRunner> task_runner_;
};

}  // namespace service_manager

#endif  // SERVICES_SERVICE_MANAGER_PUBLIC_CPP_INTERFACE_BINDER_H_
