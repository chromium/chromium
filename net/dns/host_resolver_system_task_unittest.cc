// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Note that most functionality of HostResolverSystemTask is tested indirectly
// via the HostResolverManager tests.

#include "net/dns/host_resolver_system_task.h"

#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/test_simple_task_runner.h"
#include "base/threading/thread.h"
#include "base/time/time.h"
#include "net/base/address_list.h"
#include "net/base/features.h"
#include "net/base/ip_address.h"
#include "net/base/ip_endpoint.h"
#include "net/base/net_errors.h"
#include "net/base/network_handle.h"
#include "net/base/request_priority.h"
#include "net/base/scheduler/task_runner.h"
#include "net/dns/host_resolver.h"
#include "net/dns/host_resolver_internal_result_test_util.h"
#include "net/dns/mock_host_resolver.h"
#include "net/log/net_log_with_source.h"
#include "net/test/test_with_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::testing::ElementsAre;
using ::testing::Optional;
using ::testing::Pointee;
using ::testing::UnorderedElementsAre;

namespace net {
namespace {

TEST(HostResolverSystemTaskTest, ConvertResults) {
  const IPEndPoint kExpectedIpv4(IPAddress(192, 0, 2, 45), 51123);
  const IPEndPoint kExpectedIpv6(
      IPAddress::FromIPLiteral("2001:db8::45").value(), 51124);
  constexpr std::string_view kExpectedDomain = "domain.test";

  constexpr base::Time kNow;
  constexpr base::TimeTicks kNowTicks;

  AddressList address_list;
  address_list.push_back(kExpectedIpv4);
  address_list.push_back(kExpectedIpv6);

  std::set<std::unique_ptr<HostResolverInternalResult>> results =
      HostResolverSystemTask::ConvertSystemResults(
          kExpectedDomain, {DnsQueryType::A, DnsQueryType::AAAA}, address_list,
          kNow, kNowTicks);

  EXPECT_THAT(results,
              UnorderedElementsAre(
                  Pointee(ExpectHostResolverInternalDataResult(
                      std::string(kExpectedDomain), DnsQueryType::A,
                      HostResolverInternalResult::Source::kUnknown,
                      Optional(kNowTicks + HostResolverSystemTask::kTtl),
                      Optional(kNow + HostResolverSystemTask::kTtl),
                      ElementsAre(kExpectedIpv4))),
                  Pointee(ExpectHostResolverInternalDataResult(
                      std::string(kExpectedDomain), DnsQueryType::AAAA,
                      HostResolverInternalResult::Source::kUnknown,
                      Optional(kNowTicks + HostResolverSystemTask::kTtl),
                      Optional(kNow + HostResolverSystemTask::kTtl),
                      ElementsAre(kExpectedIpv6)))));
}

TEST(HostResolverSystemTaskTest, ConvertIpv4OnlyResults) {
  const IPEndPoint kExpectedIpv4(IPAddress(192, 0, 2, 45), 51123);
  constexpr std::string_view kExpectedDomain = "domain.test";

  constexpr base::Time kNow;
  constexpr base::TimeTicks kNowTicks;

  AddressList address_list;
  address_list.push_back(kExpectedIpv4);

  std::set<std::unique_ptr<HostResolverInternalResult>> results =
      HostResolverSystemTask::ConvertSystemResults(
          kExpectedDomain, {DnsQueryType::A}, address_list, kNow, kNowTicks);

  EXPECT_THAT(results,
              UnorderedElementsAre(Pointee(ExpectHostResolverInternalDataResult(
                  std::string(kExpectedDomain), DnsQueryType::A,
                  HostResolverInternalResult::Source::kUnknown,
                  Optional(kNowTicks + HostResolverSystemTask::kTtl),
                  Optional(kNow + HostResolverSystemTask::kTtl),
                  ElementsAre(kExpectedIpv4)))));
}

TEST(HostResolverSystemTaskTest, ConvertEmptyResults) {
  constexpr std::string_view kExpectedDomain = "domain.test";

  constexpr base::Time kNow;
  constexpr base::TimeTicks kNowTicks;

  std::set<std::unique_ptr<HostResolverInternalResult>> results =
      HostResolverSystemTask::ConvertSystemResults(
          kExpectedDomain, {DnsQueryType::A, DnsQueryType::AAAA}, AddressList(),
          kNow, kNowTicks);

  EXPECT_THAT(results,
              UnorderedElementsAre(
                  Pointee(ExpectHostResolverInternalErrorResult(
                      std::string(kExpectedDomain), DnsQueryType::A,
                      HostResolverInternalResult::Source::kUnknown,
                      Optional(kNowTicks + HostResolverSystemTask::kTtl),
                      Optional(kNow + HostResolverSystemTask::kTtl),
                      ERR_NAME_NOT_RESOLVED)),
                  Pointee(ExpectHostResolverInternalErrorResult(
                      std::string(kExpectedDomain), DnsQueryType::AAAA,
                      HostResolverInternalResult::Source::kUnknown,
                      Optional(kNowTicks + HostResolverSystemTask::kTtl),
                      Optional(kNow + HostResolverSystemTask::kTtl),
                      ERR_NAME_NOT_RESOLVED))));
}

TEST(HostResolverSystemTaskTest, ConvertResultsWithAlias) {
  const IPEndPoint kExpectedIpv4(IPAddress(192, 0, 2, 45), 51123);
  const IPEndPoint kExpectedIpv6(
      IPAddress::FromIPLiteral("2001:db8::45").value(), 51124);
  constexpr std::string_view kExpectedDomain = "domain.test";
  constexpr std::string_view kExpectedAliasTarget = "alias.target.test";

  constexpr base::Time kNow;
  constexpr base::TimeTicks kNowTicks;

  AddressList address_list;
  address_list.push_back(kExpectedIpv4);
  address_list.push_back(kExpectedIpv6);
  address_list.SetDnsAliases({std::string(kExpectedAliasTarget)});

  std::set<std::unique_ptr<HostResolverInternalResult>> results =
      HostResolverSystemTask::ConvertSystemResults(
          kExpectedDomain, {DnsQueryType::A, DnsQueryType::AAAA}, address_list,
          kNow, kNowTicks);

  EXPECT_THAT(results,
              UnorderedElementsAre(
                  Pointee(ExpectHostResolverInternalDataResult(
                      std::string(kExpectedAliasTarget), DnsQueryType::A,
                      HostResolverInternalResult::Source::kUnknown,
                      Optional(kNowTicks + HostResolverSystemTask::kTtl),
                      Optional(kNow + HostResolverSystemTask::kTtl),
                      ElementsAre(kExpectedIpv4))),
                  Pointee(ExpectHostResolverInternalDataResult(
                      std::string(kExpectedAliasTarget), DnsQueryType::AAAA,
                      HostResolverInternalResult::Source::kUnknown,
                      Optional(kNowTicks + HostResolverSystemTask::kTtl),
                      Optional(kNow + HostResolverSystemTask::kTtl),
                      ElementsAre(kExpectedIpv6))),
                  Pointee(ExpectHostResolverInternalAliasResult(
                      std::string(kExpectedDomain), DnsQueryType::A,
                      HostResolverInternalResult::Source::kUnknown,
                      Optional(kNowTicks + HostResolverSystemTask::kTtl),
                      Optional(kNow + HostResolverSystemTask::kTtl),
                      std::string(kExpectedAliasTarget))),
                  Pointee(ExpectHostResolverInternalAliasResult(
                      std::string(kExpectedDomain), DnsQueryType::AAAA,
                      HostResolverInternalResult::Source::kUnknown,
                      Optional(kNowTicks + HostResolverSystemTask::kTtl),
                      Optional(kNow + HostResolverSystemTask::kTtl),
                      std::string(kExpectedAliasTarget)))));
}

TEST(HostResolverSystemTaskTest, ConvertIpv6OnlyResultsWithAlias) {
  const IPEndPoint kExpectedIpv6(
      IPAddress::FromIPLiteral("2001:db8::45").value(), 51124);
  constexpr std::string_view kExpectedDomain = "domain.test";
  constexpr std::string_view kExpectedAliasTarget = "alias.target.test";

  constexpr base::Time kNow;
  constexpr base::TimeTicks kNowTicks;

  AddressList address_list;
  address_list.push_back(kExpectedIpv6);
  address_list.SetDnsAliases({std::string(kExpectedAliasTarget)});

  std::set<std::unique_ptr<HostResolverInternalResult>> results =
      HostResolverSystemTask::ConvertSystemResults(
          kExpectedDomain, {DnsQueryType::AAAA}, address_list, kNow, kNowTicks);

  EXPECT_THAT(results,
              UnorderedElementsAre(
                  Pointee(ExpectHostResolverInternalDataResult(
                      std::string(kExpectedAliasTarget), DnsQueryType::AAAA,
                      HostResolverInternalResult::Source::kUnknown,
                      Optional(kNowTicks + HostResolverSystemTask::kTtl),
                      Optional(kNow + HostResolverSystemTask::kTtl),
                      ElementsAre(kExpectedIpv6))),
                  Pointee(ExpectHostResolverInternalAliasResult(
                      std::string(kExpectedDomain), DnsQueryType::AAAA,
                      HostResolverInternalResult::Source::kUnknown,
                      Optional(kNowTicks + HostResolverSystemTask::kTtl),
                      Optional(kNow + HostResolverSystemTask::kTtl),
                      std::string(kExpectedAliasTarget)))));
}

TEST(HostResolverSystemTaskTest,
     GetTaskRunnerFallbackOffNetTaskSchedulerThread) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kNetTaskScheduler, features::kNetTaskSchedulerHostResolver},
      {});
  NetTaskEnvironment task_environment;

  // On the `NetTaskScheduler` thread, returns the prioritized task runner.
  EXPECT_TRUE(net::IsOnNetTaskSchedulerThread());
  EXPECT_EQ(HostResolver::GetTaskRunner(RequestPriority::HIGHEST),
            net::GetTaskRunner(RequestPriority::HIGHEST));
  EXPECT_NE(HostResolver::GetTaskRunner(RequestPriority::HIGHEST),
            base::SingleThreadTaskRunner::GetCurrentDefault());

  // Off the `NetTaskScheduler` thread, falls back to that thread's default
  // `SingleThreadTaskRunner` without triggering the scheduler thread CHECK.
  base::Thread other_thread("HostResolverFallbackThread");
  ASSERT_TRUE(other_thread.Start());

  base::test::TestFuture<bool> future;
  other_thread.task_runner()->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce([]() {
        return !net::IsOnNetTaskSchedulerThread() &&
               HostResolver::GetTaskRunner(RequestPriority::HIGHEST) ==
                   base::SingleThreadTaskRunner::GetCurrentDefault();
      }),
      future.GetCallback());
  EXPECT_TRUE(future.Get());
}

class HostResolverSystemTaskSchedulerTest
    : public ::testing::TestWithParam<bool> {
 protected:
  bool IsHostResolverSchedulerEnabled() const { return GetParam(); }

  std::vector<std::string> RunReplyOrderTest(RequestPriority priority) {
    base::test::ScopedFeatureList feature_list;
    if (IsHostResolverSchedulerEnabled()) {
      feature_list.InitWithFeatures({features::kNetTaskScheduler,
                                     features::kNetTaskSchedulerHostResolver},
                                    {});
    } else {
      feature_list.InitWithFeatures({features::kNetTaskScheduler},
                                    {features::kNetTaskSchedulerHostResolver});
    }
    NetTaskEnvironment task_environment;

    auto worker_runner = base::MakeRefCounted<base::TestSimpleTaskRunner>();
    SetSystemDnsResolutionTaskRunnerForTesting(worker_runner);
    base::ScopedClosureRunner reset_override(
        base::BindOnce(&SetSystemDnsResolutionTaskRunnerForTesting, nullptr));

    HostResolverSystemTask::Params params(CreateCatchAllHostResolverProc(),
                                          /*max_retry_attempts=*/0);
    auto task = HostResolverSystemTask::Create(
        "example.test", ADDRESS_FAMILY_IPV4, /*flags=*/0, priority, params,
        NetLogWithSource(), handles::kInvalidNetworkHandle);

    std::vector<std::string> execution_order;
    task->Start(base::BindLambdaForTesting(
        [&](const AddressList& addr_list, int os_error, int net_error) {
          EXPECT_EQ(net_error, OK);
          execution_order.push_back("reply");
        }));

    // Queue a default-priority task before the worker completes and posts the
    // reply callback.
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindLambdaForTesting(
                       [&]() { execution_order.push_back("default"); }));

    // Execute the worker task synchronously so the reply callback is posted
    // before the main thread runs queued tasks.
    worker_runner->RunPendingTasks();

    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();

    return execution_order;
  }
};

TEST_P(HostResolverSystemTaskSchedulerTest, PrioritizesReplyCallback) {
  std::vector<std::string> execution_order =
      RunReplyOrderTest(RequestPriority::HIGHEST);
  if (IsHostResolverSchedulerEnabled()) {
    EXPECT_THAT(execution_order, ElementsAre("reply", "default"));
  } else {
    EXPECT_THAT(execution_order, ElementsAre("default", "reply"));
  }
}

TEST_P(HostResolverSystemTaskSchedulerTest,
       DoesNotPreemptDefaultPriorityReplyCallback) {
  std::vector<std::string> execution_order =
      RunReplyOrderTest(RequestPriority::DEFAULT_PRIORITY);
  EXPECT_THAT(execution_order, ElementsAre("default", "reply"));
}

INSTANTIATE_TEST_SUITE_P(All,
                         HostResolverSystemTaskSchedulerTest,
                         testing::Bool());

TEST(HostResolverSystemTaskTest, RunsOnThreadPoolSequencedTaskRunner) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kNetTaskScheduler, features::kNetTaskSchedulerHostResolver},
      {});
  NetTaskEnvironment task_environment;

  scoped_refptr<base::SequencedTaskRunner> sequenced_runner =
      base::ThreadPool::CreateSequencedTaskRunner({});
  base::test::TestFuture<int, bool> future;
  sequenced_runner->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](scoped_refptr<base::SequencedTaskRunner> runner,
             base::OnceCallback<void(int, bool)> done_cb) {
            EXPECT_FALSE(base::SingleThreadTaskRunner::HasCurrentDefault());
            EXPECT_FALSE(net::IsOnNetTaskSchedulerThread());

            HostResolverSystemTask::Params params(
                CreateCatchAllHostResolverProc(), /*max_retry_attempts=*/1);
            auto task = HostResolverSystemTask::Create(
                "example.test", ADDRESS_FAMILY_IPV4, /*flags=*/0,
                RequestPriority::HIGHEST, params, NetLogWithSource(),
                handles::kInvalidNetworkHandle);
            HostResolverSystemTask* task_ptr = task.get();
            task_ptr->Start(base::BindOnce(
                [](std::unique_ptr<HostResolverSystemTask> /*task*/,
                   scoped_refptr<base::SequencedTaskRunner> runner,
                   base::OnceCallback<void(int, bool)> done_cb,
                   const AddressList& addr_list, int os_error, int net_error) {
                  std::move(done_cb).Run(net_error,
                                         runner->RunsTasksInCurrentSequence());
                },
                std::move(task), std::move(runner), std::move(done_cb)));
          },
          sequenced_runner, future.GetSequenceBoundCallback()));

  auto [resolved_net_error, callback_ran_on_sequenced_runner] = future.Get();
  EXPECT_EQ(resolved_net_error, OK);
  EXPECT_TRUE(callback_ran_on_sequenced_runner);
}

}  // namespace
}  // namespace net
