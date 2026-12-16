// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/components/certificate_provider/sign_requests.h"

#include <optional>
#include <utility>

namespace chromeos {
namespace certificate_provider {

SignRequests::Request::Request(
    const scoped_refptr<net::X509Certificate>& certificate,
    const std::optional<AccountId>& authenticating_user_account_id,
    CertificateRequestType request_type,
    net::SSLPrivateKey::SignCallback callback)
    : certificate(certificate),
      authenticating_user_account_id(authenticating_user_account_id),
      request_type(request_type),
      callback(std::move(callback)) {}

SignRequests::Request::Request(Request&& other) noexcept = default;

SignRequests::Request& SignRequests::Request::operator=(Request&&) = default;

SignRequests::Request::~Request() = default;

SignRequests::RequestsState::RequestsState() = default;

SignRequests::RequestsState::RequestsState(RequestsState&& other) = default;

SignRequests::RequestsState::~RequestsState() = default;

SignRequests::SignRequests() = default;

SignRequests::~SignRequests() = default;

int SignRequests::AddRequest(
    const std::string& extension_id,
    const scoped_refptr<net::X509Certificate>& certificate,
    const std::optional<AccountId>& authenticating_user_account_id,
    CertificateRequestType request_type,
    net::SSLPrivateKey::SignCallback callback) {
  RequestsState& state = extension_to_requests_[extension_id];
  const int request_id = state.next_free_id++;
  state.pending_requests.emplace(
      request_id, Request(certificate, authenticating_user_account_id,
                          request_type, std::move(callback)));
  return request_id;
}

std::vector<SignRequests::ExtensionNameRequestIdPair>
SignRequests::FindRequestsForAuthenticatingUser(
    const AccountId& authenticating_user_account_id) const {
  std::vector<ExtensionNameRequestIdPair> found_requests;
  for (const auto& extension_entry : extension_to_requests_) {
    const std::string& extension_id = extension_entry.first;
    const RequestsState& extension_requests = extension_entry.second;
    for (const auto& entry : extension_requests.pending_requests) {
      const int request_id = entry.first;
      const Request& request = entry.second;
      if (request.authenticating_user_account_id ==
          authenticating_user_account_id) {
        found_requests.emplace_back(extension_id, request_id);
      }
    }
  }
  return found_requests;
}

std::optional<SignRequests::Request> SignRequests::RemoveRequest(
    const std::string& extension_id,
    int request_id) {
  const auto ext_it = extension_to_requests_.find(extension_id);
  if (ext_it == extension_to_requests_.end()) {
    return std::nullopt;
  }
  std::map<int, Request>& pending = ext_it->second.pending_requests;
  const auto it = pending.find(request_id);
  if (it == pending.end()) {
    return std::nullopt;
  }
  Request request = std::move(it->second);
  pending.erase(it);
  return request;
}

std::vector<net::SSLPrivateKey::SignCallback> SignRequests::RemoveAllRequests(
    const std::string& extension_id) {
  std::vector<net::SSLPrivateKey::SignCallback> callbacks;
  for (auto& entry : extension_to_requests_[extension_id].pending_requests) {
    callbacks.push_back(std::move(entry.second.callback));
  }
  extension_to_requests_.erase(extension_id);
  return callbacks;
}

}  // namespace certificate_provider
}  // namespace chromeos
