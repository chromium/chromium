// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/network/public/cpp/orb/orb_api.h"

#include <memory>
#include <string>
#include <string_view>

#include "base/memory/scoped_refptr.h"
#include "base/pickle.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_version.h"
#include "services/network/public/cpp/orb/orb_impl.h"
#include "services/network/public/mojom/url_response_head.mojom.h"

namespace network::orb {

namespace {

scoped_refptr<net::HttpResponseHeaders> CopyStatusLineOnly(
    const net::HttpResponseHeaders& headers) {
  const std::string status_line = headers.GetStatusLine();
  const net::HttpVersion version = headers.GetHttpVersion();
  // Prefer HttpResponseHeaders::Builder when supported (HTTP/1.0, 1.1, 2.0) to
  // avoid re-parsing and re-recording the Net.HttpResponseCode2 UMA histogram.
  if (version == net::HttpVersion(1, 0) || version == net::HttpVersion(1, 1) ||
      version == net::HttpVersion(2, 0)) {
    const size_t space = status_line.find(' ');
    if (space != std::string::npos) {
      return net::HttpResponseHeaders::Builder(
                 version, std::string_view(status_line).substr(space + 1))
          .Build();
    }
  }
  // Fall back to the Pickle constructor (e.g., for HTTP/0.9, which Builder does
  // not accept) so Net.HttpResponseCode2 is not recorded a second time.
  base::Pickle pickle;
  pickle.WriteString(status_line);
  base::PickleIterator iter(pickle);
  return base::MakeRefCounted<net::HttpResponseHeaders>(&iter);
}

}  // namespace

ResponseAnalyzer::~ResponseAnalyzer() = default;

// static
std::unique_ptr<ResponseAnalyzer> ResponseAnalyzer::Create(
    PerFactoryState* state) {
  return std::make_unique<OpaqueResponseBlockingAnalyzer>(state);
}

void SanitizeBlockedResponseHeaders(network::mojom::URLResponseHead& response) {
  response.content_length = 0;
  if (response.headers) {
    response.headers = CopyStatusLineOnly(*response.headers);
  }
}

}  // namespace network::orb
