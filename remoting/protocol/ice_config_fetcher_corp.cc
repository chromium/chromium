// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/protocol/ice_config_fetcher_corp.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/time/time.h"
#include "remoting/base/http_status.h"
#include "remoting/base/oauth_token_getter.h"
#include "remoting/proto/network_traversal_service.h"
#include "remoting/protocol/ice_config.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"

namespace remoting::protocol {

IceConfigFetcherCorp::IceConfigFetcherCorp(
    const std::string& refresh_token,
    const std::string& service_account_email,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory)
    : service_client_(refresh_token,
                      service_account_email,
                      url_loader_factory) {}

IceConfigFetcherCorp::IceConfigFetcherCorp(
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    std::unique_ptr<OAuthTokenGetter> oauth_token_getter)
    : service_client_(url_loader_factory, std::move(oauth_token_getter)) {}

IceConfigFetcherCorp::~IceConfigFetcherCorp() = default;

// static
IceConfig IceConfigFetcherCorp::ParseIceConfig(
    const internal::GenerateIceConfigResponseStruct& response) {
  IceConfig ice_config;
  for (const auto& server : response.stun_servers) {
    for (const auto& url : server.urls) {
      if (!url.starts_with("stun:") || !ice_config.AddStunServer(url)) {
        LOG(WARNING) << "Invalid STUN server URL: " << url;
      }
    }
  }
  // Holds the lowest allowed bitrate for any given TURN server, since we do not
  // know which server will be selected for the P2P connection.
  std::optional<int64_t> max_bitrate_kbps;
  for (const auto& server : response.turn_servers) {
    for (const auto& url : server.urls) {
      if (!(url.starts_with("turn:") || url.starts_with("turns:")) ||
          !ice_config.AddServer(url, server.username, server.credential)) {
        LOG(WARNING) << "Invalid TURN server URL: " << url;
      }
    }
    if (server.max_rate_kbps.has_value() && *server.max_rate_kbps > 0) {
      max_bitrate_kbps =
          std::min(max_bitrate_kbps.value_or(*server.max_rate_kbps),
                   *server.max_rate_kbps);
    }
  }
  if (max_bitrate_kbps.has_value()) {
    // Upper bound on max_bitrate_kbps so downstream bps conversion (* 1000 in
    // WebrtcTransport) cannot overflow signed int.
    static constexpr int kMaxBitrateKbps =
        std::numeric_limits<int>::max() / 1000;
    ice_config.max_bitrate_kbps =
        static_cast<int>(std::min<int64_t>(*max_bitrate_kbps, kMaxBitrateKbps));
  }
  if (ice_config.stun_servers.empty() && ice_config.turn_servers.empty()) {
    ice_config.expiration_time = base::Time::Now();
  } else {
    // Upper bound on server-supplied ICE config lifetime to prevent overflow or
    // stale caching on malformed responses.
    static constexpr base::TimeDelta kMaxLifetimeDuration = base::Days(7);
    base::TimeDelta lifetime = std::clamp(
        response.lifetime_duration, base::TimeDelta(), kMaxLifetimeDuration);
    ice_config.expiration_time = base::Time::Now() + lifetime;
  }

  return ice_config;
}

void IceConfigFetcherCorp::GetIceConfig(OnIceConfigCallback callback) {
  CHECK(callback);

  service_client_.GenerateIceConfig(
      base::BindOnce(&IceConfigFetcherCorp::OnResponse,
                     weak_factory_.GetWeakPtr(), std::move(callback)));
}

void IceConfigFetcherCorp::OnResponse(
    OnIceConfigCallback callback,
    const HttpStatus& status,
    std::unique_ptr<internal::GenerateIceConfigResponseStruct> response) {
  if (!status.ok()) {
    LOG(ERROR) << "GenerateIceConfig request failed. Error code: "
               << static_cast<int>(status.error_code())
               << ", message: " << status.error_message();
    std::move(callback).Run(std::nullopt);
    return;
  }
  if (!response) {
    LOG(ERROR) << "GenerateIceConfig returned an empty response.";
    std::move(callback).Run(std::nullopt);
    return;
  }

  std::move(callback).Run(ParseIceConfig(*response));
}

}  // namespace remoting::protocol
