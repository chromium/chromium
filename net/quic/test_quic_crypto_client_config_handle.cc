// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/quic/test_quic_crypto_client_config_handle.h"

namespace net {

TestQuicCryptoClientConfigHandle::TestQuicCryptoClientConfigHandle(
    quic::QuicCryptoClientConfig* crypto_config,
    std::optional<QuicZeroRttNoTicketReason> no_ticket_reason)
    : crypto_config_(crypto_config), no_ticket_reason_(no_ticket_reason) {}

TestQuicCryptoClientConfigHandle::~TestQuicCryptoClientConfigHandle() = default;

quic::QuicCryptoClientConfig* TestQuicCryptoClientConfigHandle::GetConfig()
    const {
  return crypto_config_;
}

std::optional<QuicZeroRttNoTicketReason>
TestQuicCryptoClientConfigHandle::TakeNoTicketReasonForLastLookup(
    const quic::QuicServerId& server_id) {
  return no_ticket_reason_;
}

}  // namespace net
