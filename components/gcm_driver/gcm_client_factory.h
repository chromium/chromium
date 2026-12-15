// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_GCM_DRIVER_GCM_CLIENT_FACTORY_H_
#define COMPONENTS_GCM_DRIVER_GCM_CLIENT_FACTORY_H_

#include <memory>

#include "base/memory/scoped_refptr.h"

namespace base {
class SequencedTaskRunner;
}  // namespace base

namespace fcm {
struct ChromeBuildInfo;
}  // namespace fcm

namespace network {
class SharedURLLoaderFactory;
}  // namespace network

namespace gcm {

class GCMClient;
class GCMRegistrationManager;

class GCMClientFactory {
 public:
  GCMClientFactory();

  GCMClientFactory(const GCMClientFactory&) = delete;
  GCMClientFactory& operator=(const GCMClientFactory&) = delete;

  virtual ~GCMClientFactory();

  // Creates a new instance of GCMClient. The testing code could override this
  // to provide a mocked instance.
  virtual std::unique_ptr<GCMClient> BuildInstance();

  // Creates a new instance of `GCMRegistrationManager` for `gcm_client`, which
  // must already be initialized and outlive the returned manager.
  virtual std::unique_ptr<GCMRegistrationManager> BuildRegistrationManager(
      GCMClient& gcm_client,
      const fcm::ChromeBuildInfo& chrome_build_info,
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      scoped_refptr<base::SequencedTaskRunner> io_task_runner);
};

}  // namespace gcm

#endif  // COMPONENTS_GCM_DRIVER_GCM_CLIENT_FACTORY_H_
