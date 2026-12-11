// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/test_blocklist_state_fetcher.h"

#include "components/safe_browsing/core/browser/db/sb_test_util.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/mojom/url_loader.mojom.h"

namespace extensions {
namespace {

class DummySharedURLLoaderFactory : public network::SharedURLLoaderFactory {
 public:
  DummySharedURLLoaderFactory() = default;

  // network::URLLoaderFactory implementation:
  void CreateLoaderAndStart(
      mojo::PendingReceiver<network::mojom::URLLoader> loader,
      int32_t request_id,
      uint32_t options,
      const network::ResourceRequest& request,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation)
      override {
    // Ensure the client pipe doesn't get closed to avoid SimpleURLLoader seeing
    // a connection error.
    clients_.push_back(std::move(client));
  }

  void Clone(mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver)
      override {
    NOTREACHED();
  }

  // network::PendingSharedURLLoaderFactory implementation
  std::unique_ptr<network::PendingSharedURLLoaderFactory> Clone() override {
    NOTREACHED();
  }

 private:
  friend class base::RefCounted<DummySharedURLLoaderFactory>;
  ~DummySharedURLLoaderFactory() override = default;

  std::vector<mojo::PendingRemote<network::mojom::URLLoaderClient>> clients_;
};

}  // namespace

TestBlocklistStateFetcher::TestBlocklistStateFetcher(
    BlocklistStateFetcher* fetcher)
    : fetcher_(fetcher) {
  fetcher_->SetSafeBrowsingConfig(safe_browsing::GetTestSBProtocolConfig());

  url_loader_factory_ = base::MakeRefCounted<DummySharedURLLoaderFactory>();
  fetcher_->url_loader_factory_ = url_loader_factory_.get();
}

TestBlocklistStateFetcher::~TestBlocklistStateFetcher() = default;

void TestBlocklistStateFetcher::SetBlocklistVerdict(
    const std::string& id,
    ClientCRXListInfoResponse_Verdict state) {
  verdicts_[id] = state;
}

bool TestBlocklistStateFetcher::HandleFetcher(const std::string& id) {
  network::SimpleURLLoader* url_loader = nullptr;
  for (const auto& [loader, request_id] : fetcher_->requests_) {
    if (request_id == id) {
      url_loader = loader.get();
      break;
    }
  }

  if (!url_loader) {
    return false;
  }

  ClientCRXListInfoResponse response;
  if (verdicts_.contains(id)) {
    response.set_verdict(verdicts_[id]);
  } else {
    response.set_verdict(ClientCRXListInfoResponse::NOT_IN_BLOCKLIST);
  }

  std::string response_str;
  response.SerializeToString(&response_str);

  fetcher_->OnURLLoaderCompleteInternal(url_loader, response_str, 200, net::OK);

  return true;
}

}  // namespace extensions
