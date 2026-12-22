// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/test/fake_trusted_vault_access_token_fetcher.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/task/sequenced_task_runner.h"

namespace trusted_vault {

FakeTrustedVaultAccessTokenFetcher::FakeTrustedVaultAccessTokenFetcher(
    const AccessTokenInfoOrError& access_token_info_or_error)
    : access_token_info_or_error_(access_token_info_or_error) {}

FakeTrustedVaultAccessTokenFetcher::~FakeTrustedVaultAccessTokenFetcher() =
    default;

void FakeTrustedVaultAccessTokenFetcher::FetchAccessToken(
    const CoreAccountId& account_id,
    TokenCallback callback) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(std::move(callback), access_token_info_or_error_));
}

std::unique_ptr<TrustedVaultAccessTokenFetcher>
FakeTrustedVaultAccessTokenFetcher::Clone() {
  return std::make_unique<FakeTrustedVaultAccessTokenFetcher>(
      access_token_info_or_error_);
}

}  // namespace trusted_vault
