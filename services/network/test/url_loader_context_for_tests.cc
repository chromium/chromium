// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/network/test/url_loader_context_for_tests.h"

namespace network {

URLLoaderContextForTests::URLLoaderContextForTests() = default;
URLLoaderContextForTests::~URLLoaderContextForTests() = default;

bool URLLoaderContextForTests::ShouldRequireIsolationInfo() const {
  return false;
}

const cors::OriginAccessList& URLLoaderContextForTests::GetOriginAccessList()
    const {
  return origin_access_list_;
}

const mojom::URLLoaderFactoryParams&
URLLoaderContextForTests::GetFactoryParams() const {
  return factory_params_;
}

mojom::CrossOriginEmbedderPolicyReporter*
URLLoaderContextForTests::GetCoepReporter() const {
  return nullptr;
}

mojom::DocumentIsolationPolicyReporter*
URLLoaderContextForTests::GetDipReporter() const {
  return nullptr;
}

scoped_refptr<RefCountedDeviceBoundSessionAccessObserverRemote>
URLLoaderContextForTests::GetDeviceBoundSessionAccessObserverSharedRemote()
    const {
  return nullptr;
}

mojom::NetworkContextClient* URLLoaderContextForTests::GetNetworkContextClient()
    const {
  return network_context_client_;
}

mojom::TrustedURLLoaderHeaderClient*
URLLoaderContextForTests::GetUrlLoaderHeaderClient() const {
  return nullptr;
}

net::URLRequestContext* URLLoaderContextForTests::GetUrlRequestContext() const {
  return url_request_context_;
}

scoped_refptr<ResourceSchedulerClient>
URLLoaderContextForTests::GetResourceSchedulerClient() const {
  return resource_scheduler_client_;
}

orb::PerFactoryState& URLLoaderContextForTests::GetMutableOrbState() {
  return orb_state_;
}

bool URLLoaderContextForTests::DataUseUpdatesEnabled() {
  return false;
}

URLLoaderContextForTests::SentDevToolsResponseRecord::
    SentDevToolsResponseRecord(std::string devtools_request_id,
                               GURL url,
                               mojom::DevToolsResponseRecordPtr record)
    : devtools_request_id(std::move(devtools_request_id)),
      url(std::move(url)),
      record(std::move(record)) {}
URLLoaderContextForTests::SentDevToolsResponseRecord::
    SentDevToolsResponseRecord(SentDevToolsResponseRecord&&) = default;
URLLoaderContextForTests::SentDevToolsResponseRecord&
URLLoaderContextForTests::SentDevToolsResponseRecord::operator=(
    SentDevToolsResponseRecord&&) = default;
URLLoaderContextForTests::SentDevToolsResponseRecord::
    ~SentDevToolsResponseRecord() = default;

bool URLLoaderContextForTests::DevToolsResponseRecordsEnabled() const {
  return devtools_response_records_enabled_;
}

void URLLoaderContextForTests::SendDevToolsResponseRecord(
    const std::string& devtools_request_id,
    const GURL& url,
    mojom::DevToolsResponseRecordPtr record) {
  if (!devtools_response_records_enabled_) {
    return;
  }
  sent_devtools_response_records_.emplace_back(devtools_request_id, url,
                                               std::move(record));
}

scoped_refptr<net::HttpTransactionFactoryHandle>
URLLoaderContextForTests::GetIsolatedTransactionFactory(
    const base::UnguessableToken& throttling_profile_id,
    const GURL& url) const {
  return nullptr;
}

}  // namespace network
