// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/base/winsock_util.h"

#include <winsock2.h>

#include <stddef.h>

#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/metrics/field_trial_params.h"
#include "base/test/scoped_feature_list.h"
#include "net/base/features.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace net {
namespace {

TEST(WinsockUtilTest, ConnectWithRandomPortRetry) {
  auto run = [](bool retry_on_nobufs, base::span<const int> errors,
                int expected_rv, size_t expected_attempts) {
    size_t attempts = 0;
    int last_error = WSAENOBUFS;
    int rv = ConnectWithRandomPortRetryForTesting(
        retry_on_nobufs,
        [&] {
          CHECK_LT(attempts, errors.size());
          int err = errors[attempts++];
          if (err == 0) {
            return 0;
          }
          last_error = err;
          return SOCKET_ERROR;
        },
        [&] { return last_error; });
    EXPECT_EQ(rv, expected_rv);
    EXPECT_EQ(attempts, expected_attempts);
  };

  run(/*retry_on_nobufs=*/true, {0}, /*expected_rv=*/0,
      /*expected_attempts=*/1);
  run(/*retry_on_nobufs=*/true, {WSAENOBUFS, 0}, /*expected_rv=*/0,
      /*expected_attempts=*/2);
  run(/*retry_on_nobufs=*/true, {WSAENOBUFS, WSAENOBUFS, WSAENOBUFS, 0},
      /*expected_rv=*/SOCKET_ERROR, /*expected_attempts=*/3);
  run(/*retry_on_nobufs=*/true, {WSAEACCES, 0}, /*expected_rv=*/SOCKET_ERROR,
      /*expected_attempts=*/1);
  run(/*retry_on_nobufs=*/false, {WSAENOBUFS, 0}, /*expected_rv=*/SOCKET_ERROR,
      /*expected_attempts=*/1);

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        features::kRetryRandomPortConnectWin,
        {{features::kRetryRandomPortConnectWinMaxAttempts.name, "2"}});
    run(/*retry_on_nobufs=*/true, {WSAENOBUFS, WSAENOBUFS, 0},
        /*expected_rv=*/SOCKET_ERROR, /*expected_attempts=*/2);
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        features::kRetryRandomPortConnectWin,
        {{features::kRetryRandomPortConnectWinMaxAttempts.name, "0"}});
    run(/*retry_on_nobufs=*/true, {WSAENOBUFS, 0}, /*expected_rv=*/SOCKET_ERROR,
        /*expected_attempts=*/1);
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(features::kRetryRandomPortConnectWin);
    run(/*retry_on_nobufs=*/true, {WSAENOBUFS, 0}, /*expected_rv=*/SOCKET_ERROR,
        /*expected_attempts=*/1);
  }
}

}  // namespace
}  // namespace net
