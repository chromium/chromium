// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/dns/address_sorter_android.h"

#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "net/base/completion_once_callback.h"
#include "net/base/cronet_buildflags.h"
#include "net/base/features.h"
#include "net/base/ip_address.h"
#include "net/base/ip_endpoint.h"
#include "net/base/net_errors.h"
#include "net/base/network_anonymization_key.h"
#include "net/base/network_handle.h"
#include "net/base/test_completion_callback.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace net {
namespace {

using ::testing::ElementsAre;

IPAddress MakeAddress(std::string_view str) {
  IPAddress addr;
  CHECK(addr.AssignFromIPLiteral(str));
  return addr;
}

IPEndPoint MakeEndPoint(std::string_view str) {
  return IPEndPoint(MakeAddress(str), /*port=*/0);
}

void OnSortComplete(std::vector<IPEndPoint>* sorted_buf,
                    CompletionOnceCallback callback,
                    bool success,
                    std::vector<IPEndPoint> sorted) {
  if (success) {
    *sorted_buf = std::move(sorted);
  }
  std::move(callback).Run(success ? OK : ERR_FAILED);
}

TEST(AddressSorterAndroidTest, SortEmpty) {
  base::test::TaskEnvironment task_environment;
  const base::HistogramTester histogram_tester;
  AddressSorterAndroid sorter(base::BindLambdaForTesting(
      [](handles::NetworkHandle, const std::vector<IPAddress>&)
          -> base::expected<std::vector<IPAddress>, Error> {
        ADD_FAILURE() << "SortAddresses should not be called for <= 1 endpoint";
        return base::unexpected(ERR_UNEXPECTED);
      }));
  std::vector<IPEndPoint> endpoints;
  std::vector<IPEndPoint> result;
  TestCompletionCallback callback;

  sorter.Sort(endpoints, NetworkAnonymizationKey(),
              handles::kInvalidNetworkHandle,
              base::BindOnce(&OnSortComplete, &result, callback.callback()));

  EXPECT_EQ(OK, callback.WaitForResult());
  EXPECT_TRUE(result.empty());
  histogram_tester.ExpectTotalCount("Net.DNS.AddressSorterAndroid.Result", 0);
}

TEST(AddressSorterAndroidTest, SortSingle) {
  base::test::TaskEnvironment task_environment;
  const base::HistogramTester histogram_tester;
  AddressSorterAndroid sorter(base::BindLambdaForTesting(
      [](handles::NetworkHandle, const std::vector<IPAddress>&)
          -> base::expected<std::vector<IPAddress>, Error> {
        ADD_FAILURE() << "SortAddresses should not be called for <= 1 endpoint";
        return base::unexpected(ERR_UNEXPECTED);
      }));
  std::vector<IPEndPoint> endpoints = {MakeEndPoint("192.0.2.1")};
  std::vector<IPEndPoint> result;
  TestCompletionCallback callback;

  sorter.Sort(endpoints, NetworkAnonymizationKey(),
              handles::kInvalidNetworkHandle,
              base::BindOnce(&OnSortComplete, &result, callback.callback()));

  EXPECT_EQ(OK, callback.WaitForResult());
  EXPECT_THAT(result, ElementsAre(MakeEndPoint("192.0.2.1")));
  histogram_tester.ExpectTotalCount("Net.DNS.AddressSorterAndroid.Result", 0);
}

TEST(AddressSorterAndroidTest, SortMulti) {
  base::test::TaskEnvironment task_environment;
  const base::HistogramTester histogram_tester;
  constexpr handles::NetworkHandle kTargetNetwork = 12345;
  AddressSorterAndroid sorter(base::BindLambdaForTesting(
      [](handles::NetworkHandle network,
         const std::vector<IPAddress>& addresses)
          -> base::expected<std::vector<IPAddress>, Error> {
        EXPECT_EQ(kTargetNetwork, network);
        EXPECT_THAT(
            addresses,
            ElementsAre(MakeAddress("192.0.2.1"), MakeAddress("::1"),
                        MakeAddress("2001:db8::1"), MakeAddress("127.0.0.1")));
        return std::vector<IPAddress>{
            MakeAddress("::1"),
            MakeAddress("2001:db8::1"),
            MakeAddress("127.0.0.1"),
            MakeAddress("192.0.2.1"),
        };
      }));
  std::vector<IPEndPoint> endpoints = {
      MakeEndPoint("192.0.2.1"),
      MakeEndPoint("::1"),
      MakeEndPoint("2001:db8::1"),
      MakeEndPoint("127.0.0.1"),
  };
  std::vector<IPEndPoint> result;
  TestCompletionCallback callback;

  sorter.Sort(endpoints, NetworkAnonymizationKey(), kTargetNetwork,
              base::BindOnce(&OnSortComplete, &result, callback.callback()));

  EXPECT_EQ(OK, callback.WaitForResult());
  EXPECT_THAT(
      result,
      ElementsAre(MakeEndPoint("::1"), MakeEndPoint("2001:db8::1"),
                  MakeEndPoint("127.0.0.1"), MakeEndPoint("192.0.2.1")));
  histogram_tester.ExpectUniqueSample("Net.DNS.AddressSorterAndroid.Result", OK,
                                      1);
}

TEST(AddressSorterAndroidTest, SortFallbackOnError) {
  base::test::TaskEnvironment task_environment;
  const base::HistogramTester histogram_tester;
  AddressSorterAndroid sorter(base::BindLambdaForTesting(
      [](handles::NetworkHandle, const std::vector<IPAddress>&)
          -> base::expected<std::vector<IPAddress>, Error> {
        return base::unexpected(ERR_FAILED);
      }));
  std::vector<IPEndPoint> endpoints = {
      MakeEndPoint("192.0.2.1"),
      MakeEndPoint("::1"),
  };
  std::vector<IPEndPoint> result;
  TestCompletionCallback callback;

  sorter.Sort(endpoints, NetworkAnonymizationKey(),
              handles::kInvalidNetworkHandle,
              base::BindOnce(&OnSortComplete, &result, callback.callback()));

  EXPECT_EQ(OK, callback.WaitForResult());
  EXPECT_EQ(endpoints, result);
  histogram_tester.ExpectUniqueSample("Net.DNS.AddressSorterAndroid.Result",
                                      -ERR_FAILED, 1);
}

TEST(AddressSorterAndroidTest, SortPrunedResult) {
  base::test::TaskEnvironment task_environment;
  const base::HistogramTester histogram_tester;
  AddressSorterAndroid sorter(base::BindLambdaForTesting(
      [](handles::NetworkHandle, const std::vector<IPAddress>&)
          -> base::expected<std::vector<IPAddress>, Error> {
        return std::vector<IPAddress>{MakeAddress("::1")};
      }));
  std::vector<IPEndPoint> endpoints = {
      MakeEndPoint("192.0.2.1"),
      MakeEndPoint("::1"),
  };
  std::vector<IPEndPoint> result;
  TestCompletionCallback callback;

  sorter.Sort(endpoints, NetworkAnonymizationKey(),
              handles::kInvalidNetworkHandle,
              base::BindOnce(&OnSortComplete, &result, callback.callback()));

  EXPECT_EQ(OK, callback.WaitForResult());
  EXPECT_THAT(result, ElementsAre(MakeEndPoint("::1")));
  histogram_tester.ExpectUniqueSample("Net.DNS.AddressSorterAndroid.Result", OK,
                                      1);
}

TEST(AddressSorterAndroidTest, CreateAddressSorterWithFeatureEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kOptimizedAndroidIPSorting);
  // IO TaskEnvironment is required when CreateAddressSorter() falls back to
  // AddressSorterPosix in non-AOSP builds.
  base::test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::IO);
  const base::HistogramTester histogram_tester;

  std::unique_ptr<AddressSorter> sorter = AddressSorter::CreateAddressSorter();
  ASSERT_NE(nullptr, sorter);

  std::vector<IPEndPoint> endpoints = {
      MakeEndPoint("127.0.0.1"),
      MakeEndPoint("::1"),
  };
  std::vector<IPEndPoint> result;
  TestCompletionCallback callback;
  sorter->Sort(endpoints, NetworkAnonymizationKey(),
               handles::kInvalidNetworkHandle,
               base::BindOnce(&OnSortComplete, &result, callback.callback()));
  EXPECT_EQ(OK, callback.WaitForResult());

#if BUILDFLAG(CRONET_FOR_AOSP_BUILD)
  EXPECT_THAT(result,
              ElementsAre(MakeEndPoint("::1"), MakeEndPoint("127.0.0.1")));
  histogram_tester.ExpectTotalCount("Net.Android.SortAddressesDuration", 1);
  histogram_tester.ExpectUniqueSample("Net.DNS.AddressSorterAndroid.Result", OK,
                                      1);
  histogram_tester.ExpectTotalCount("Net.DNS.AddressSorterPosix.SortDuration",
                                    0);
#else
  histogram_tester.ExpectTotalCount("Net.Android.SortAddressesDuration", 0);
  histogram_tester.ExpectTotalCount("Net.DNS.AddressSorterAndroid.Result", 0);
  if (base::TimeTicks::IsHighResolution()) {
    histogram_tester.ExpectTotalCount("Net.DNS.AddressSorterPosix.SortDuration",
                                      1);
  }
#endif
}

}  // namespace
}  // namespace net
