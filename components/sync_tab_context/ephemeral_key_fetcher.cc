// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync_tab_context/ephemeral_key_fetcher.h"

#include <memory>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/time/time.h"
#include "third_party/tink/src/tink/aead.h"

namespace sync_tab_context {

EphemeralKeyFetcher::Result::Result(
    std::unique_ptr<crypto::tink::Aead> ephemeral_key,
    std::string name,
    base::Time expire_time)
    : ephemeral_key(std::move(ephemeral_key)),
      name(std::move(name)),
      expire_time(expire_time) {
  CHECK(this->ephemeral_key);
}

EphemeralKeyFetcher::Result::Result(Result&&) = default;

EphemeralKeyFetcher::Result& EphemeralKeyFetcher::Result::operator=(Result&&) =
    default;

EphemeralKeyFetcher::Result::~Result() = default;

}  // namespace sync_tab_context
