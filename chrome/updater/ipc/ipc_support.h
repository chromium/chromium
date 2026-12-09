// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_UPDATER_IPC_IPC_SUPPORT_H_
#define CHROME_UPDATER_IPC_IPC_SUPPORT_H_

#include <memory>

#include "base/threading/thread.h"
#include "mojo/core/embedder/embedder.h"
#include "mojo/core/embedder/scoped_ipc_support.h"

namespace updater {

// Whether the Mojo node of a process is a broker.
enum class MojoRole {
  kBroker,
  kNonBroker,
};

class ScopedIPCSupportWrapper {
 public:
  // Initializes Mojo for this process and keeps IPC support running until this
  // object is destroyed. Pass `MojoRole::kNonBroker` only in a process that
  // accepts a non-isolated invitation (`mojo::IncomingInvitation::Accept`) from
  // a broker; such a process can't use isolated connections, which the rest of
  // the updater's IPC uses.
  explicit ScopedIPCSupportWrapper(MojoRole role = MojoRole::kBroker);
  ScopedIPCSupportWrapper(const ScopedIPCSupportWrapper&) = delete;
  ScopedIPCSupportWrapper& operator=(const ScopedIPCSupportWrapper&) = delete;
  ~ScopedIPCSupportWrapper();

 private:
  base::Thread ipc_thread_ = base::Thread("ipc!");
  std::unique_ptr<mojo::core::ScopedIPCSupport> ipc_support_;
};

}  // namespace updater

#endif  // CHROME_UPDATER_IPC_IPC_SUPPORT_H_
