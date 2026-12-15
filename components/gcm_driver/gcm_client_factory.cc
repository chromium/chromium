// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/gcm_driver/gcm_client_factory.h"

#include <utility>

#include "base/memory/scoped_refptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/default_clock.h"
#include "components/fcm/engine/chrome_build_info.h"
#include "components/fcm/engine/fcm_internals_builder.h"
#include "components/gcm_driver/gcm_client_impl.h"
#include "components/gcm_driver/gcm_registration_manager.h"
#include "components/gcm_driver/gcm_registration_manager_impl.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"

namespace gcm {

std::unique_ptr<GCMClient> GCMClientFactory::BuildInstance() {
  return std::make_unique<GCMClientImpl>(
      std::make_unique<fcm::FcmInternalsBuilder>());
}

std::unique_ptr<GCMRegistrationManager>
GCMClientFactory::BuildRegistrationManager(
    GCMClient& gcm_client,
    const fcm::ChromeBuildInfo& chrome_build_info,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    scoped_refptr<base::SequencedTaskRunner> io_task_runner) {
  return std::make_unique<GCMRegistrationManagerImpl>(
      gcm_client, *base::DefaultClock::GetInstance(), chrome_build_info,
      std::move(url_loader_factory), std::move(io_task_runner));
}

GCMClientFactory::GCMClientFactory() = default;

GCMClientFactory::~GCMClientFactory() = default;

}  // namespace gcm
