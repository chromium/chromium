// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/metrics/debug/metrics_internals_utils.h"

#include "base/test/task_environment.h"
#include "base/values.h"
#include "components/metrics/test/test_metrics_service_client.h"
#include "components/prefs/testing_pref_service.h"
#include "components/ukm/ukm_service.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace metrics {
namespace {

TEST(MetricsInternalsUtilsTest, GetUkmSummaryGatedByIsDebugDataAllowed) {
  base::test::TaskEnvironment task_environment;
  TestingPrefServiceSimple prefs;
  ukm::UkmService::RegisterPrefs(prefs.registry());

  TestMetricsServiceClient client;
  ukm::UkmService ukm_service(&prefs, &client,
                              /*demographics_provider=*/nullptr);

  EXPECT_TRUE(GetUkmSummary(nullptr).empty());

  client.set_metrics_debug_data_allowed(true);
  EXPECT_FALSE(GetUkmSummary(&ukm_service).empty());

  client.set_metrics_debug_data_allowed(false);
  EXPECT_TRUE(GetUkmSummary(&ukm_service).empty());
}

}  // namespace
}  // namespace metrics
