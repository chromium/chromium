// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/services/sharing/nearby/platform/wifi_direct_server_socket.h"

#include <netinet/in.h>
#include <stddef.h>
#include <sys/socket.h>

#include <memory>
#include <utility>

#include "base/files/scoped_file.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/rand_util.h"
#include "base/run_loop.h"
#include "base/synchronization/condition_variable.h"
#include "base/synchronization/lock.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/test/test_timeouts.h"
#include "base/thread_annotations.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "chromeos/ash/services/nearby/public/cpp/fake_firewall_hole.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "net/base/net_errors.h"
#include "net/base/network_handle.h"
#include "net/socket/socket_descriptor.h"
#include "net/socket/tcp_client_socket.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

constexpr char kTestIPv4Address[] = "127.0.0.1";
constexpr uint16_t kMinPort = 49152;  // Arbitrary port used for WifiLan.
constexpr uint16_t kMaxPort = 65535;

constexpr char kAcceptResultMetricName[] =
    "Nearby.Connections.WifiDirect.ServerSocket.Accept.Result";
constexpr char kAcceptErrorMetricName[] =
    "Nearby.Connections.WifiDirect.ServerSocket.Accept.Error";

// SequencedTaskRunner wrapper that lets tests synchronize on task posting
// without polling TaskEnvironment internals.
class ObservingTaskRunner : public base::SequencedTaskRunner {
 public:
  explicit ObservingTaskRunner(
      scoped_refptr<base::SequencedTaskRunner> delegate)
      : delegate_(std::move(delegate)) {}

  bool PostDelayedTask(const base::Location& from_here,
                       base::OnceClosure task,
                       base::TimeDelta delay) override {
    scoped_refptr<ObservingTaskRunner> self(this);
    bool posted = delegate_->PostDelayedTask(from_here, std::move(task), delay);
    if (posted) {
      OnTaskPosted();
    }
    return posted;
  }

  bool PostNonNestableDelayedTask(const base::Location& from_here,
                                  base::OnceClosure task,
                                  base::TimeDelta delay) override {
    scoped_refptr<ObservingTaskRunner> self(this);
    bool posted = delegate_->PostNonNestableDelayedTask(from_here,
                                                        std::move(task), delay);
    if (posted) {
      OnTaskPosted();
    }
    return posted;
  }

  bool RunsTasksInCurrentSequence() const override {
    return delegate_->RunsTasksInCurrentSequence();
  }

  size_t posted_task_count() const {
    base::AutoLock lock(lock_);
    return posted_task_count_;
  }

  bool WaitForPostedTaskCount(size_t target_count) {
    base::AutoLock lock(lock_);
    const base::TimeTicks deadline =
        base::TimeTicks::Now() + TestTimeouts::action_timeout();
    while (posted_task_count_ < target_count) {
      const base::TimeDelta remaining = deadline - base::TimeTicks::Now();
      if (remaining <= base::TimeDelta()) {
        return false;
      }
      cv_.TimedWait(remaining);
    }
    return true;
  }

 private:
  ~ObservingTaskRunner() override = default;

  void OnTaskPosted() {
    base::AutoLock lock(lock_);
    ++posted_task_count_;
    cv_.Broadcast();
  }

  scoped_refptr<base::SequencedTaskRunner> delegate_;
  mutable base::Lock lock_;
  base::ConditionVariable cv_{&lock_};
  size_t posted_task_count_ GUARDED_BY(lock_) = 0;
};

}  // namespace

namespace nearby::chrome {

class WifiDirectServerSocketTest : public ::testing::Test {
 public:
  // ::testing::Test
  void SetUp() override {
    socket_task_runner_ = base::MakeRefCounted<ObservingTaskRunner>(
        task_environment_.GetMainThreadTaskRunner());

    mojo::PendingRemote<::sharing::mojom::FirewallHole> firewall_hole;
    firewall_hole_ = mojo::MakeSelfOwnedReceiver(
        std::make_unique<ash::nearby::FakeFirewallHole>(),
        firewall_hole.InitWithNewPipeAndPassReceiver());

    auto fd = base::ScopedFD(
        net::CreatePlatformSocket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    ASSERT_GE(fd.get(), 0);
    const int raw_fd = fd.get();
    mojo::PlatformHandle handle(std::move(fd));

    auto tcp_server_socket =
        std::make_unique<net::TCPServerSocket>(nullptr, net::NetLogSource());
    int adopt_result = tcp_server_socket->AdoptSocket(raw_fd);
    if (adopt_result != net::OK) {
      handle.release();
    }
    ASSERT_EQ(adopt_result, net::OK);

    std::optional<net::IPAddress> address =
        net::IPAddress::FromIPLiteral(kTestIPv4Address);
    // Pick a random port for each test run, otherwise the `Listen` call below
    // has a chance to return ADDRESS_IN_USE(-147).
    port_ = static_cast<uint16_t>(kMinPort +
                                  base::RandGenerator(kMaxPort - kMinPort + 1));
    net::IPEndPoint end_point(*address, port_);
    int listen_result = tcp_server_socket->Listen(end_point,
                                                  /*backlog=*/1,
                                                  /*ipv6_only=*/std::nullopt);
    if (listen_result != net::OK) {
      handle.release();
    }
    ASSERT_EQ(listen_result, net::OK);

    // Create the subject under test, using the main thread task runner so that
    // the socket operations happen on the same thread they were created.
    server_socket_ = std::make_unique<WifiDirectServerSocket>(
        socket_task_runner_, std::move(handle), std::move(firewall_hole),
        std::move(tcp_server_socket));
    EXPECT_FALSE(base::IsFDOwned(raw_fd));
  }

  void ConnectToSocket() {
    auto ip_endpoint = net::IPEndPoint(
        net::IPAddress::FromIPLiteral(kTestIPv4Address).value(), port_);
    client_socket_ = std::make_unique<net::TCPClientSocket>(
        net::AddressList(ip_endpoint), nullptr, nullptr, nullptr,
        net::NetLogSource(),
        // This is used only for testing in scenarios that do not involve
        // multiple networks. With that in mind, it's safe to always use the
        // default network.
        net::handles::kInvalidNetworkHandle);
    int result = client_socket_->Connect(base::BindOnce(
        &WifiDirectServerSocketTest::OnConnect, base::Unretained(this)));
    if (result != net::ERR_IO_PENDING) {
      OnConnect(result);
    }
  }

  void OnConnect(int result) {
    EXPECT_EQ(result, net::OK);
    client_socket_->Disconnect();
  }

  WifiDirectServerSocket* socket() { return server_socket_.get(); }
  uint16_t port() { return port_; }
  base::HistogramTester& histogram_tester() { return histogram_tester_; }
  const scoped_refptr<ObservingTaskRunner>& socket_task_runner() {
    return socket_task_runner_;
  }

  void CloseFirewallHole() { firewall_hole_->Close(); }

  void PostOnSocketTaskRunner(base::OnceClosure task) {
    socket_task_runner_->PostTask(FROM_HERE, std::move(task));
  }

  void PostOnWorker(base::RunLoop* run_loop, base::OnceClosure task) {
    base::ThreadPool::CreateSequencedTaskRunner({base::MayBlock()})
        ->PostTaskAndReply(FROM_HERE, std::move(task), run_loop->QuitClosure());
  }

  void RunOnWorker(const scoped_refptr<base::SequencedTaskRunner>& worker,
                   base::OnceClosure task) {
    base::RunLoop run_loop;
    worker->PostTaskAndReply(FROM_HERE, std::move(task),
                             run_loop.QuitClosure());
    run_loop.Run();
  }

  std::unique_ptr<WifiDirectServerSocket> CreateSocketOnWorker(
      const scoped_refptr<base::SequencedTaskRunner>& worker,
      mojo::PendingRemote<::sharing::mojom::FirewallHole> firewall_hole) {
    auto fd = base::ScopedFD(
        net::CreatePlatformSocket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    EXPECT_GE(fd.get(), 0);
    mojo::PlatformHandle handle(std::move(fd));

    auto tcp_server_socket =
        std::make_unique<net::TCPServerSocket>(nullptr, net::NetLogSource());
    int adopt_result = tcp_server_socket->AdoptSocket(handle.GetFD().get());
    if (adopt_result != net::OK) {
      handle.release();
    }
    EXPECT_EQ(adopt_result, net::OK);
    net::IPEndPoint end_point(
        net::IPAddress::FromIPLiteral(kTestIPv4Address).value(), /*port=*/0);
    int listen_result = tcp_server_socket->Listen(end_point, /*backlog=*/1,
                                                  /*ipv6_only=*/std::nullopt);
    if (listen_result != net::OK) {
      handle.release();
    }
    EXPECT_EQ(listen_result, net::OK);

    std::unique_ptr<WifiDirectServerSocket> server_socket;
    RunOnWorker(
        worker,
        base::BindLambdaForTesting(
            [this, &server_socket, handle = std::move(handle),
             firewall_hole = std::move(firewall_hole),
             tcp_server_socket = std::move(tcp_server_socket)]() mutable {
              server_socket = std::make_unique<WifiDirectServerSocket>(
                  socket_task_runner_, std::move(handle),
                  std::move(firewall_hole), std::move(tcp_server_socket));
            }));
    base::RunLoop().RunUntilIdle();
    return server_socket;
  }

  // Starts `Accept()` on a worker thread and runs its `DoAccept` task on
  // `socket_task_runner_` so the underlying socket owns a pending accept.
  [[nodiscard]] bool StartPendingAccept(
      base::RunLoop* accept_run_loop,
      base::WaitableEvent* accept_returned = nullptr) {
    base::RunLoop().RunUntilIdle();
    const size_t before_accept = socket_task_runner_->posted_task_count();
    PostOnWorker(accept_run_loop,
                 base::BindLambdaForTesting([this, accept_returned] {
                   EXPECT_FALSE(socket()->Accept());
                   if (accept_returned) {
                     accept_returned->Signal();
                   }
                 }));
    if (!socket_task_runner_->WaitForPostedTaskCount(before_accept + 1)) {
      return false;
    }
    base::RunLoop().RunUntilIdle();
    return true;
  }

  void RunOnTaskRunner(base::OnceClosure task) {
    base::RunLoop run_loop;
    base::ThreadPool::CreateSequencedTaskRunner({base::MayBlock()})
        ->PostTaskAndReply(FROM_HERE, std::move(task), run_loop.QuitClosure());
    run_loop.Run();
  }

  void RunDelayedOnTaskRunner(base::TimeDelta delay, base::OnceClosure task) {
    base::ThreadPool::CreateSequencedTaskRunner({base::MayBlock()})
        ->PostDelayedTask(FROM_HERE, std::move(task), delay);
  }

  void RunDelayedOnIOThread(base::TimeDelta delay, base::OnceClosure task) {
    task_environment_.GetMainThreadTaskRunner()->PostDelayedTask(
        FROM_HERE, std::move(task), delay);
  }

 private:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::IO};
  scoped_refptr<ObservingTaskRunner> socket_task_runner_;
  mojo::SelfOwnedReceiverRef<::sharing::mojom::FirewallHole> firewall_hole_;
  std::unique_ptr<WifiDirectServerSocket> server_socket_;
  uint16_t port_;
  std::unique_ptr<net::TCPClientSocket> client_socket_;
  base::HistogramTester histogram_tester_;
};

TEST_F(WifiDirectServerSocketTest, Close) {
  RunOnTaskRunner(base::BindOnce(
      [](WifiDirectServerSocket* socket) {
        base::ScopedAllowBaseSyncPrimitivesForTesting allow;
        EXPECT_TRUE(socket->Close().Ok());
      },
      socket()));
}

TEST_F(WifiDirectServerSocketTest, Close_MultipleCalls) {
  RunOnTaskRunner(base::BindOnce(
      [](WifiDirectServerSocket* socket) {
        base::ScopedAllowBaseSyncPrimitivesForTesting allow;
        EXPECT_TRUE(socket->Close().Ok());
        EXPECT_FALSE(socket->Close().Ok());
      },
      socket()));
}

TEST_F(WifiDirectServerSocketTest, Close_WhileAccepting) {
  base::RunLoop close_run_loop;
  RunDelayedOnTaskRunner(
      base::Seconds(1),
      base::BindOnce(
          [](WifiDirectServerSocket* socket) {
            base::ScopedAllowBaseSyncPrimitivesForTesting allow;
            EXPECT_TRUE(socket->Close().Ok());
          },
          socket())
          .Then(close_run_loop.QuitClosure()));

  RunOnTaskRunner(base::BindOnce(
      [](WifiDirectServerSocket* socket) {
        base::ScopedAllowBaseSyncPrimitivesForTesting allow;
        EXPECT_FALSE(socket->Accept());
      },
      socket()));
  close_run_loop.Run();
}

TEST_F(WifiDirectServerSocketTest, Close_OnSocketTaskRunner) {
  EXPECT_TRUE(socket()->Close().Ok());
  EXPECT_FALSE(socket()->Close().Ok());
}

TEST_F(WifiDirectServerSocketTest, Close_WhileAccepting_WaitsForSocketCleanup) {
  base::ScopedAllowBaseSyncPrimitivesForTesting allow;

  base::WaitableEvent accept_returned;
  base::RunLoop accept_run_loop;
  ASSERT_TRUE(StartPendingAccept(&accept_run_loop, &accept_returned));

  // Call `Close()` off-thread while `socket_task_runner()` is not pumping.
  const size_t before_close = socket_task_runner()->posted_task_count();
  base::RunLoop close_run_loop;
  PostOnWorker(&close_run_loop, base::BindLambdaForTesting([this] {
    EXPECT_TRUE(socket()->Close().Ok());
  }));
  ASSERT_TRUE(socket_task_runner()->WaitForPostedTaskCount(before_close + 1));

  // `Accept()` owns the output parameters of the pending accept operation, so
  // it must stay blocked until `CloseSocket()` destroys the server socket.
  EXPECT_FALSE(accept_returned.TimedWait(TestTimeouts::tiny_timeout()));

  close_run_loop.Run();
  accept_run_loop.Run();
}

TEST_F(WifiDirectServerSocketTest, Accept_WaitsForQueuedDoAcceptAfterClose) {
  base::RunLoop().RunUntilIdle();

  // Queue `CloseSocket` on `socket_task_runner()` without pumping the loop.
  const size_t before_close = socket_task_runner()->posted_task_count();
  base::RunLoop close_run_loop;
  PostOnWorker(&close_run_loop, base::BindLambdaForTesting([this] {
    EXPECT_TRUE(socket()->Close().Ok());
  }));
  ASSERT_TRUE(socket_task_runner()->WaitForPostedTaskCount(before_close + 1));

  // Place a barrier between `CloseSocket` and the queued `DoAccept` below to
  // verify `Accept()` stays blocked until its own `DoAccept` task runs.
  base::WaitableEvent accept_returned;
  PostOnSocketTaskRunner(base::BindLambdaForTesting([&] {
    base::ScopedAllowBaseSyncPrimitivesForTesting allow;
    EXPECT_FALSE(accept_returned.TimedWait(TestTimeouts::tiny_timeout()));
  }));

  const size_t before_accept = socket_task_runner()->posted_task_count();
  base::RunLoop accept_run_loop;
  PostOnWorker(&accept_run_loop,
               base::BindLambdaForTesting([this, &accept_returned] {
                 EXPECT_FALSE(socket()->Accept());
                 accept_returned.Signal();
               }));
  ASSERT_TRUE(socket_task_runner()->WaitForPostedTaskCount(before_accept + 1));

  close_run_loop.Run();
  accept_run_loop.Run();

  histogram_tester().ExpectTotalCount(kAcceptResultMetricName, 1);
  histogram_tester().ExpectBucketCount(kAcceptResultMetricName,
                                       /*bucket:failure=*/0, 1);
  histogram_tester().ExpectTotalCount(kAcceptErrorMetricName, 1);
  histogram_tester().ExpectBucketCount(
      kAcceptErrorMetricName, WifiDirectServerSocketError::kSocketClosed, 1);
}

TEST_F(WifiDirectServerSocketTest, Accept_UnblocksOnFirewallHoleDisconnect) {
  base::RunLoop accept_run_loop;
  ASSERT_TRUE(StartPendingAccept(&accept_run_loop));

  CloseFirewallHole();
  accept_run_loop.Run();

  histogram_tester().ExpectTotalCount(kAcceptResultMetricName, 1);
  histogram_tester().ExpectBucketCount(kAcceptResultMetricName,
                                       /*bucket:failure=*/0, 1);
}

TEST_F(WifiDirectServerSocketTest, Accept_AfterFirewallHoleDisconnect) {
  CloseFirewallHole();
  base::RunLoop().RunUntilIdle();

  RunOnTaskRunner(
      base::BindLambdaForTesting([this] { EXPECT_FALSE(socket()->Accept()); }));

  histogram_tester().ExpectTotalCount(kAcceptResultMetricName, 1);
  histogram_tester().ExpectBucketCount(kAcceptResultMetricName,
                                       /*bucket:failure=*/0, 1);
  histogram_tester().ExpectTotalCount(kAcceptErrorMetricName, 1);
  histogram_tester().ExpectBucketCount(
      kAcceptErrorMetricName,
      WifiDirectServerSocketError::kFirewallHoleDisconnected, 1);
}

TEST_F(WifiDirectServerSocketTest, Close_ResetsFirewallHole) {
  ash::nearby::FakeFirewallHole fake_firewall_hole;
  mojo::Receiver<::sharing::mojom::FirewallHole> receiver(&fake_firewall_hole);
  mojo::PendingRemote<::sharing::mojom::FirewallHole> pending_firewall_hole =
      receiver.BindNewPipeAndPassRemote();
  base::RunLoop firewall_hole_closed;
  receiver.set_disconnect_handler(firewall_hole_closed.QuitClosure());

  auto worker = base::ThreadPool::CreateSequencedTaskRunner({base::MayBlock()});
  std::unique_ptr<WifiDirectServerSocket> server_socket =
      CreateSocketOnWorker(worker, std::move(pending_firewall_hole));

  // Keep `server_socket` alive to verify `Close()` resets `firewall_hole_`
  // immediately on `socket_task_runner()`.
  RunOnWorker(worker, base::BindLambdaForTesting(
                          [&] { EXPECT_TRUE(server_socket->Close().Ok()); }));

  firewall_hole_closed.Run();

  RunOnWorker(worker, base::BindLambdaForTesting(
                          [socket = std::move(server_socket)]() mutable {
                            socket.reset();
                          }));
}

TEST_F(WifiDirectServerSocketTest,
       Destroy_OnTaskRunner_WithPendingFirewallHoleDisconnect) {
  ash::nearby::FakeFirewallHole fake_firewall_hole;
  mojo::Receiver<::sharing::mojom::FirewallHole> receiver(&fake_firewall_hole);
  auto worker = base::ThreadPool::CreateSequencedTaskRunner({base::MayBlock()});
  std::unique_ptr<WifiDirectServerSocket> server_socket =
      CreateSocketOnWorker(worker, receiver.BindNewPipeAndPassRemote());

  // Disconnect the firewall hole without pumping `socket_task_runner()` so
  // Mojo's watcher notification is queued first.
  const size_t before_disconnect = socket_task_runner()->posted_task_count();
  receiver.reset();
  ASSERT_TRUE(
      socket_task_runner()->WaitForPostedTaskCount(before_disconnect + 1));

  // Queue destruction behind Mojo's watcher notification on
  // `socket_task_runner()`: when the watcher runs, `SharedRemote` posts
  // `OnFirewallHoleDisconnect` behind this task, so `server_socket` is
  // destroyed on `socket_task_runner()` while `OnFirewallHoleDisconnect` is
  // still queued.
  size_t count_after_queueing_destroy = 0;
  PostOnSocketTaskRunner(base::BindLambdaForTesting([&] {
    EXPECT_GT(socket_task_runner()->posted_task_count(),
              count_after_queueing_destroy);
    server_socket.reset();
  }));
  count_after_queueing_destroy = socket_task_runner()->posted_task_count();

  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(server_socket);
}

TEST_F(WifiDirectServerSocketTest,
       Destroy_OffTaskRunner_WithPendingFirewallHoleDisconnect) {
  ash::nearby::FakeFirewallHole fake_firewall_hole;
  mojo::Receiver<::sharing::mojom::FirewallHole> receiver(&fake_firewall_hole);
  auto worker = base::ThreadPool::CreateSequencedTaskRunner({base::MayBlock()});
  std::unique_ptr<WifiDirectServerSocket> server_socket =
      CreateSocketOnWorker(worker, receiver.BindNewPipeAndPassRemote());

  // Disconnect the firewall hole without pumping `socket_task_runner()` so
  // Mojo's watcher notification is queued first.
  const size_t before_disconnect = socket_task_runner()->posted_task_count();
  receiver.reset();
  ASSERT_TRUE(
      socket_task_runner()->WaitForPostedTaskCount(before_disconnect + 1));

  // Destroy off-sequence (without `ScopedAllowBaseSyncPrimitivesForTesting`,
  // matching Nearby's `MayBlock` thread-pool teardown) and wait until
  // `CloseSocket` is queued behind Mojo's watcher notification.
  const size_t before_close = socket_task_runner()->posted_task_count();
  base::WaitableEvent destruction_finished;
  base::RunLoop destroy_run_loop;
  worker->PostTaskAndReply(
      FROM_HERE,
      base::BindLambdaForTesting(
          [socket = std::move(server_socket), &destruction_finished]() mutable {
            socket.reset();
            destruction_finished.Signal();
          }),
      destroy_run_loop.QuitClosure());
  ASSERT_TRUE(socket_task_runner()->WaitForPostedTaskCount(before_close + 1));

  // Queue a barrier behind `CloseSocket` that waits for destruction to finish
  // before letting the queued `OnFirewallHoleDisconnect` task execute.
  size_t count_after_barrier = 0;
  PostOnSocketTaskRunner(base::BindLambdaForTesting([&] {
    base::ScopedAllowBaseSyncPrimitivesForTesting allow_barrier;
    EXPECT_GT(socket_task_runner()->posted_task_count(), count_after_barrier);
    destruction_finished.Wait();
  }));
  count_after_barrier = socket_task_runner()->posted_task_count();

  destroy_run_loop.Run();
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(destruction_finished.IsSignaled());
}

TEST_F(WifiDirectServerSocketTest, GetIPAddress) {
  EXPECT_EQ(socket()->GetIPAddress(), kTestIPv4Address);
}

TEST_F(WifiDirectServerSocketTest, GetPort) {
  EXPECT_EQ(socket()->GetPort(), port());
}

TEST_F(WifiDirectServerSocketTest, Accept_ConnectionBeforeAccept) {
  histogram_tester().ExpectTotalCount(kAcceptResultMetricName, 0);
  histogram_tester().ExpectTotalCount(kAcceptErrorMetricName, 0);

  // Connect to the socket before `Accept` is called to queue up a pending
  // connection.
  ConnectToSocket();

  RunOnTaskRunner(base::BindOnce(
      [](WifiDirectServerSocket* socket) {
        base::ScopedAllowBaseSyncPrimitivesForTesting allow;
        EXPECT_TRUE(socket->Accept());
      },
      socket()));

  histogram_tester().ExpectTotalCount(kAcceptResultMetricName, 1);
  histogram_tester().ExpectBucketCount(kAcceptResultMetricName,
                                       /*bucket:success=*/1, 1);
  histogram_tester().ExpectTotalCount(kAcceptErrorMetricName, 0);
}

TEST_F(WifiDirectServerSocketTest, Accept_ConnectionAfterAccept) {
  histogram_tester().ExpectTotalCount(kAcceptResultMetricName, 0);
  histogram_tester().ExpectTotalCount(kAcceptErrorMetricName, 0);

  RunDelayedOnIOThread(
      base::Seconds(1),
      base::BindOnce(&WifiDirectServerSocketTest::ConnectToSocket,
                     base::Unretained(this)));

  RunOnTaskRunner(base::BindOnce(
      [](WifiDirectServerSocket* socket) {
        base::ScopedAllowBaseSyncPrimitivesForTesting allow;
        EXPECT_TRUE(socket->Accept());
      },
      socket()));

  histogram_tester().ExpectTotalCount(kAcceptResultMetricName, 1);
  histogram_tester().ExpectBucketCount(kAcceptResultMetricName,
                                       /*bucket:true=*/1, 1);
  histogram_tester().ExpectTotalCount(kAcceptErrorMetricName, 0);
}

}  // namespace nearby::chrome
