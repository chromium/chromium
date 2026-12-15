// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/gcm_driver/fake_gcm_client_factory.h"

#include <memory>

#include "base/memory/scoped_refptr.h"
#include "base/task/sequenced_task_runner.h"
#include "components/fcm/engine/chrome_build_info.h"
#include "components/gcm_driver/fake_gcm_registration_manager.h"
#include "components/gcm_driver/gcm_client.h"
#include "components/gcm_driver/gcm_registration_manager.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"

namespace gcm {

FakeGCMClientFactory::FakeGCMClientFactory(
    const scoped_refptr<base::SequencedTaskRunner>& ui_thread,
    const scoped_refptr<base::SequencedTaskRunner>& io_thread)
    : ui_thread_(ui_thread), io_thread_(io_thread) {}

FakeGCMClientFactory::~FakeGCMClientFactory() = default;

std::unique_ptr<GCMClient> FakeGCMClientFactory::BuildInstance() {
  return std::unique_ptr<GCMClient>(new FakeGCMClient(ui_thread_, io_thread_));
}

std::unique_ptr<GCMRegistrationManager>
FakeGCMClientFactory::BuildRegistrationManager(
    GCMClient& gcm_client,
    const fcm::ChromeBuildInfo& chrome_build_info,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    scoped_refptr<base::SequencedTaskRunner> io_task_runner) {
  return std::make_unique<FakeGCMRegistrationManager>();
}

}  // namespace gcm
