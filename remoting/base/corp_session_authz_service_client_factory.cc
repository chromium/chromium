// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/corp_session_authz_service_client_factory.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/task/sequenced_task_runner.h"
#include "remoting/base/corp_session_authz_service_client.h"
#include "remoting/base/oauth_token_getter_proxy.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"

namespace remoting {

CorpSessionAuthzServiceClientFactory::CorpSessionAuthzServiceClientFactory(
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    base::WeakPtr<OAuthTokenGetter> oauth_token_getter,
    std::string_view support_id)
    : url_loader_factory_(std::move(url_loader_factory)),
      oauth_token_getter_(std::move(oauth_token_getter)),
      oauth_token_getter_task_runner_(
          base::SequencedTaskRunner::GetCurrentDefault()),
      support_id_(support_id) {
  CHECK(url_loader_factory_);
}

CorpSessionAuthzServiceClientFactory::~CorpSessionAuthzServiceClientFactory() =
    default;

std::unique_ptr<SessionAuthzServiceClient>
CorpSessionAuthzServiceClientFactory::Create() {
  return std::make_unique<CorpSessionAuthzServiceClient>(
      url_loader_factory_,
      std::make_unique<OAuthTokenGetterProxy>(oauth_token_getter_,
                                              oauth_token_getter_task_runner_),
      support_id_);
}

AuthenticationMethod CorpSessionAuthzServiceClientFactory::method() {
  return AuthenticationMethod::CORP_SESSION_AUTHZ_SPAKE2_CURVE25519;
}

}  // namespace remoting
