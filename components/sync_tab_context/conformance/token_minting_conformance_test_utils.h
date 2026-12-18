// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SYNC_TAB_CONTEXT_CONFORMANCE_TOKEN_MINTING_CONFORMANCE_TEST_UTILS_H_
#define COMPONENTS_SYNC_TAB_CONTEXT_CONFORMANCE_TOKEN_MINTING_CONFORMANCE_TEST_UTILS_H_

// Shared helpers for loading and verifying token-minting conformance test
// vectors across unit and end-to-end test runners.

#include <optional>
#include <string>
#include <string_view>

#include "components/sync_tab_context/conformance/token_minting_conformance_test.pb.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace sync_tab_context {

// Loads the shared token-minting conformance test suite from
// `token_minting_conformance_tests.textproto` using the build-time protobuf
// descriptor set.
TokenMintingConformanceTestSuite LoadTokenMintingConformanceTestSuite();

// Serializes the simulated ephemeral-key endpoint response in `input` to raw
// HTTP response bytes, or returns `std::nullopt` when `server_response` is
// omitted (indicating no ephemeral-key request is expected).
std::optional<std::string> SerializeConformanceServerResponse(
    const TokenMintingConformanceTestCase::Input& input);

// Verifies that `minted_token` satisfies `expectation`.
testing::AssertionResult VerifyConformanceTokenResult(
    std::optional<std::string_view> minted_token,
    const TokenMintingConformanceTestCase::Expectation& expectation);

}  // namespace sync_tab_context

#endif  // COMPONENTS_SYNC_TAB_CONTEXT_CONFORMANCE_TOKEN_MINTING_CONFORMANCE_TEST_UTILS_H_
