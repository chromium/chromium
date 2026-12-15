// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_WINDOWS_SERVICES_ELEVATED_TRACING_SERVICE_ELEVATED_TRACING_SERVICE_DELEGATE_H_
#define CHROME_WINDOWS_SERVICES_ELEVATED_TRACING_SERVICE_ELEVATED_TRACING_SERVICE_DELEGATE_H_

#include <optional>

#include "base/containers/heap_array.h"
#include "base/functional/callback_forward.h"
#include "base/functional/function_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/threading/thread.h"
#include "base/win/windows_types.h"
#include "chrome/windows_services/service_program/service_delegate.h"
#include "mojo/core/embedder/scoped_ipc_support.h"

namespace elevated_tracing_service {

class SessionRegistry;

class Delegate : public ServiceDelegate {
 public:
  Delegate();
  ~Delegate() override;

  // ServiceDelegate:
  uint16_t GetLogEventCategory() override;
  uint32_t GetLogEventMessageId() override;
  base::expected<base::HeapArray<FactoryAndClsid>, HRESULT>
  CreateClassFactories() override;
  bool PreRun() override;
  HRESULT Run(const base::CommandLine& command_line,
              base::OnceClosure on_service_stopping,
              base::FunctionRef<HRESULT(base::OnceClosure)>
                  register_class_objects) override;
  void OnServiceControlStop() override;

  SessionRegistry& session_registry_for_testing();

 private:
  base::Thread ipc_thread_{"IPC"};
  std::optional<mojo::core::ScopedIPCSupport> ipc_support_;
  scoped_refptr<SessionRegistry> session_registry_;
};

}  // namespace elevated_tracing_service

#endif  // CHROME_WINDOWS_SERVICES_ELEVATED_TRACING_SERVICE_ELEVATED_TRACING_SERVICE_DELEGATE_H_
