// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_PROTOCOL_ICE_CONFIG_FETCHER_CORP_H_
#define REMOTING_PROTOCOL_ICE_CONFIG_FETCHER_CORP_H_

#include <memory>
#include <string>

#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "remoting/base/corp_service_client.h"
#include "remoting/protocol/ice_config_fetcher.h"

namespace network {
class SharedURLLoaderFactory;
}  // namespace network

namespace remoting {

class HttpStatus;
class OAuthTokenGetter;

namespace internal {
struct GenerateIceConfigResponseStruct;
}  // namespace internal

}  // namespace remoting

namespace remoting::protocol {

struct IceConfig;

// IceConfigFetcher that fetches IceConfig from the Corp NetworkTraversal API.
class IceConfigFetcherCorp final : public protocol::IceConfigFetcher {
 public:
  IceConfigFetcherCorp(
      const std::string& refresh_token,
      const std::string& service_account_email,
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory);
  IceConfigFetcherCorp(
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      std::unique_ptr<OAuthTokenGetter> oauth_token_getter);

  IceConfigFetcherCorp(const IceConfigFetcherCorp&) = delete;
  IceConfigFetcherCorp& operator=(const IceConfigFetcherCorp&) = delete;

  ~IceConfigFetcherCorp() override;

  // Parses a GenerateIceConfigResponseStruct into an IceConfig.
  static IceConfig ParseIceConfig(
      const internal::GenerateIceConfigResponseStruct& response);

  // IceConfigFetcher implementation.
  void GetIceConfig(OnIceConfigCallback callback) override;

 private:
  void OnResponse(
      OnIceConfigCallback callback,
      const HttpStatus& status,
      std::unique_ptr<internal::GenerateIceConfigResponseStruct> response);

  CorpServiceClient service_client_;
  base::WeakPtrFactory<IceConfigFetcherCorp> weak_factory_{this};
};

}  // namespace remoting::protocol

#endif  // REMOTING_PROTOCOL_ICE_CONFIG_FETCHER_CORP_H_
