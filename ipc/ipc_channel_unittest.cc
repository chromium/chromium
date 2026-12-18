// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ipc/ipc_channel.h"

#include <stddef.h>
#include <stdint.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/base_paths.h"
#include "base/containers/queue.h"
#include "base/containers/span.h"
#include "base/files/file.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/platform_shared_memory_region.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/read_only_shared_memory_region.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/shared_memory_mapping.h"
#include "base/memory/unsafe_shared_memory_region.h"
#include "base/memory/writable_shared_memory_region.h"
#include "base/message_loop/message_pump_type.h"
#include "base/notreached.h"
#include "base/path_service.h"
#include "base/pickle.h"
#include "base/process/process.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/multiprocess_test.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_io_thread.h"
#include "base/test/test_shared_memory_util.h"
#include "base/test/test_timeouts.h"
#include "base/threading/thread.h"
#include "build/build_config.h"
#include "ipc/ipc.mojom.h"
#include "ipc/ipc_channel.h"
#include "ipc/ipc_channel_proxy.h"
#include "ipc/ipc_listener.h"
#include "ipc/ipc_mojo_handle_attachment.h"
#include "ipc/ipc_test.test-mojom.h"
#include "ipc/mojo_param_traits.h"
#include "ipc/param_traits_utils.h"
#include "ipc/urgent_message_observer.h"
#include "mojo/core/test/mojo_test_base.h"
#include "mojo/core/test/multiprocess_test_helper.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/associated_receiver_set.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/lib/validation_errors.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/scoped_interface_endpoint_handle.h"
#include "mojo/public/cpp/bindings/self_owned_associated_receiver.h"
#include "mojo/public/cpp/bindings/shared_remote.h"
#include "mojo/public/cpp/bindings/urgent_message_scope.h"
#include "mojo/public/cpp/system/functions.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "mojo/public/cpp/system/wait.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_FUCHSIA)
#include "base/file_descriptor_posix.h"
#include "ipc/ipc_platform_file_attachment_posix.h"
#endif

namespace ipc_channel_mojo_unittest {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

class IPCChannelTestBase : public testing::Test {
 public:
  IPCChannelTestBase() = default;

  IPCChannelTestBase(const IPCChannelTestBase&) = delete;
  IPCChannelTestBase& operator=(const IPCChannelTestBase&) = delete;

  ~IPCChannelTestBase() override = default;

  void Init(const std::string& test_client_name) {
    handle_ = helper_.StartChild(test_client_name);
  }

  bool WaitForClientShutdown() { return helper_.WaitForChildTestShutdown(); }

  void TearDown() override { base::RunLoop().RunUntilIdle(); }

  void CreateChannel(IPC::Listener* listener) {
    channel_ =
        IPC::Channel::Create(TakeHandle(), IPC::Channel::MODE_SERVER, listener,
                             base::SingleThreadTaskRunner::GetCurrentDefault(),
                             base::SingleThreadTaskRunner::GetCurrentDefault());
  }

  bool ConnectChannel() { return channel_->Connect(); }

  void DestroyChannel() { channel_.reset(); }

  IPC::Channel* channel() { return channel_.get(); }
  const base::Process& client_process() const { return helper_.test_child(); }

 protected:
  mojo::ScopedMessagePipeHandle TakeHandle() { return std::move(handle_); }

 private:
  base::test::SingleThreadTaskEnvironment task_environment_;

  mojo::ScopedMessagePipeHandle handle_;
  mojo::core::test::MultiprocessTestHelper helper_;

  std::unique_ptr<IPC::Channel> channel_;
};

class IpcChannelTestClient {
 public:
  IpcChannelTestClient() = default;
  ~IpcChannelTestClient() = default;

  void Init(mojo::ScopedMessagePipeHandle handle) {
    handle_ = std::move(handle);
  }

  void Connect(IPC::Listener* listener) {
    channel_ = IPC::Channel::Create(
        std::move(handle_), IPC::Channel::MODE_CLIENT, listener,
        base::SingleThreadTaskRunner::GetCurrentDefault(),
        base::SingleThreadTaskRunner::GetCurrentDefault());
    CHECK(channel_->Connect());
  }

  void Close() {
    channel_->Close();
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  IPC::Channel* channel() const { return channel_.get(); }

 private:
  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::SingleThreadTaskEnvironment::MainThreadType::IO};
  mojo::ScopedMessagePipeHandle handle_;
  std::unique_ptr<IPC::Channel> channel_;
};

// Use this to declare the client side for tests using IPCChannelTestBase
// when a custom test fixture class is required in the client. |test_base| must
// be derived from IpcChannelTestClient.
#define DEFINE_IPC_CHANNEL_MOJO_TEST_CLIENT_WITH_CUSTOM_FIXTURE(client_name,   \
                                                                test_base)     \
  class client_name##_MainFixture : public test_base {                         \
   public:                                                                     \
    void Main();                                                               \
  };                                                                           \
  MULTIPROCESS_TEST_MAIN_WITH_SETUP(                                           \
      client_name##TestChildMain,                                              \
      ::mojo::core::test::MultiprocessTestHelper::ChildSetup) {                \
    client_name##_MainFixture test;                                            \
    test.Init(mojo::core::test::MultiprocessTestHelper::TakePrimordialPipe()); \
    test.Main();                                                               \
    return (::testing::Test::HasFatalFailure() ||                              \
            ::testing::Test::HasNonfatalFailure())                             \
               ? 1                                                             \
               : 0;                                                            \
  }                                                                            \
  void client_name##_MainFixture::Main()

// Use this to declare the client side for tests using IPCChannelTestBase.
#define DEFINE_IPC_CHANNEL_MOJO_TEST_CLIENT(client_name)   \
  DEFINE_IPC_CHANNEL_MOJO_TEST_CLIENT_WITH_CUSTOM_FIXTURE( \
      client_name, IpcChannelTestClient)

class TestListenerBase : public IPC::Listener {
 public:
  explicit TestListenerBase(base::OnceClosure quit_closure)
      : quit_closure_(std::move(quit_closure)) {}

  ~TestListenerBase() override = default;
  void OnChannelError() override { RunQuitClosure(); }

  void RunQuitClosure() {
    if (quit_closure_)
      std::move(quit_closure_).Run();
  }

 private:
  base::OnceClosure quit_closure_;
};

using IPCChannelTest = IPCChannelTestBase;

class ListenerThatQuits : public IPC::Listener {
 public:
  explicit ListenerThatQuits(base::OnceClosure quit_closure)
      : quit_closure_(std::move(quit_closure)) {}

  void OnChannelConnected(int32_t peer_pid) override {
    std::move(quit_closure_).Run();
  }

 private:
  base::OnceClosure quit_closure_;
};

class ChannelProxyRunner {
 public:
  ChannelProxyRunner(mojo::ScopedMessagePipeHandle handle, bool for_server)
      : for_server_(for_server),
        handle_(std::move(handle)),
        io_thread_("ChannelProxyRunner IO thread") {}

  ChannelProxyRunner(const ChannelProxyRunner&) = delete;
  ChannelProxyRunner& operator=(const ChannelProxyRunner&) = delete;

  void CreateProxy(
      IPC::Listener* listener,
      IPC::UrgentMessageObserver* urgent_message_observer = nullptr) {
    io_thread_.StartWithOptions(
        base::Thread::Options(base::MessagePumpType::IO, 0));
    proxy_ = std::make_unique<IPC::ChannelProxy>(
        listener, io_thread_.task_runner(),
        base::SingleThreadTaskRunner::GetCurrentDefault());
    proxy_->SetUrgentMessageObserver(urgent_message_observer);
  }

  void RunProxy() {
    IPC::Channel::Mode mode =
        for_server_ ? IPC::Channel::MODE_SERVER : IPC::Channel::MODE_CLIENT;
    proxy_->Init(std::move(handle_), mode, true);
  }

  IPC::ChannelProxy* proxy() { return proxy_.get(); }

 private:
  const bool for_server_;

  mojo::ScopedMessagePipeHandle handle_;
  base::Thread io_thread_;
  std::unique_ptr<IPC::ChannelProxy> proxy_;
};

class IPCChannelProxyMojoTest : public IPCChannelTestBase {
 public:
  void Init(const std::string& client_name) {
    IPCChannelTestBase::Init(client_name);
    runner_ = std::make_unique<ChannelProxyRunner>(TakeHandle(), true);
  }

  void CreateProxy(
      IPC::Listener* listener,
      IPC::UrgentMessageObserver* urgent_message_observer = nullptr) {
    runner_->CreateProxy(listener, urgent_message_observer);
  }

  void RunProxy() {
    runner_->RunProxy();
  }

  void DestroyProxy() {
    runner_.reset();
    base::RunLoop().RunUntilIdle();
  }

  IPC::ChannelProxy* proxy() { return runner_->proxy(); }

 private:
  std::unique_ptr<ChannelProxyRunner> runner_;
};

class ChannelProxyClient {
 public:
  void Init(mojo::ScopedMessagePipeHandle handle) {
    runner_ = std::make_unique<ChannelProxyRunner>(std::move(handle), false);
  }

  void CreateProxy(IPC::Listener* listener) { runner_->CreateProxy(listener); }

  void RunProxy() { runner_->RunProxy(); }

  void DestroyProxy() {
    runner_.reset();
    base::RunLoop().RunUntilIdle();
  }

  void RequestQuitAndWaitForAck(IPC::mojom::SimpleTestDriver* driver) {
    base::RunLoop loop;
    driver->RequestQuit(loop.QuitClosure());
    loop.Run();
  }

  IPC::ChannelProxy* proxy() { return runner_->proxy(); }

 private:
  base::test::SingleThreadTaskEnvironment task_environment_;
  std::unique_ptr<ChannelProxyRunner> runner_;
};

class DummyListener : public IPC::Listener {};

class ListenerWithIndirectProxyAssociatedInterface
    : public IPC::Listener,
      public IPC::mojom::IndirectTestDriver,
      public IPC::mojom::PingReceiver {
 public:
  ListenerWithIndirectProxyAssociatedInterface() = default;
  ~ListenerWithIndirectProxyAssociatedInterface() override = default;

  // IPC::Listener:
  void OnAssociatedInterfaceRequest(
      const std::string& interface_name,
      mojo::ScopedInterfaceEndpointHandle handle) override {
    DCHECK(!driver_receiver_.is_bound());
    DCHECK_EQ(interface_name, IPC::mojom::IndirectTestDriver::Name_);
    driver_receiver_.Bind(
        mojo::PendingAssociatedReceiver<IPC::mojom::IndirectTestDriver>(
            std::move(handle)));
  }

  void set_ping_handler(const base::RepeatingClosure& handler) {
    ping_handler_ = handler;
  }

 private:
  // IPC::mojom::IndirectTestDriver:
  void GetPingReceiver(mojo::PendingAssociatedReceiver<IPC::mojom::PingReceiver>
                           receiver) override {
    ping_receiver_receiver_.Bind(std::move(receiver));
  }

  // IPC::mojom::PingReceiver:
  void Ping(PingCallback callback) override {
    std::move(callback).Run();
    ping_handler_.Run();
  }

  mojo::AssociatedReceiver<IPC::mojom::IndirectTestDriver> driver_receiver_{
      this};
  mojo::AssociatedReceiver<IPC::mojom::PingReceiver> ping_receiver_receiver_{
      this};

  base::RepeatingClosure ping_handler_;
};

TEST_F(IPCChannelProxyMojoTest, ProxyThreadAssociatedInterfaceIndirect) {
  // Tests that we can pipeline interface requests and subsequent messages
  // targeting proxy thread bindings, and the channel will still dispatch
  // messages appropriately.

  Init("ProxyThreadAssociatedInterfaceIndirectClient");

  ListenerWithIndirectProxyAssociatedInterface listener;
  CreateProxy(&listener);
  RunProxy();

  base::RunLoop loop;
  listener.set_ping_handler(loop.QuitClosure());
  loop.Run();

  EXPECT_TRUE(WaitForClientShutdown());

  DestroyProxy();
}

DEFINE_IPC_CHANNEL_MOJO_TEST_CLIENT_WITH_CUSTOM_FIXTURE(
    ProxyThreadAssociatedInterfaceIndirectClient,
    ChannelProxyClient) {
  DummyListener listener;
  CreateProxy(&listener);
  RunProxy();

  // Use an interface requested via another interface. On the remote end both
  // interfaces are bound on the proxy thread. This ensures that the Ping
  // message we send will still be dispatched properly even though the remote
  // endpoint may not have been bound yet by the time the message is initially
  // processed on the IO thread.
  mojo::AssociatedRemote<IPC::mojom::IndirectTestDriver> driver;
  mojo::AssociatedRemote<IPC::mojom::PingReceiver> ping_receiver;
  proxy()->GetRemoteAssociatedInterface(
      driver.BindNewEndpointAndPassReceiver());
  driver->GetPingReceiver(ping_receiver.BindNewEndpointAndPassReceiver());

  base::RunLoop loop;
  ping_receiver->Ping(loop.QuitClosure());
  loop.Run();

  DestroyProxy();
}

TEST_F(IPCChannelProxyMojoTest, AssociatedRequestClose) {
  Init("DropAssociatedRequest");

  DummyListener listener;
  CreateProxy(&listener);
  RunProxy();

  mojo::AssociatedRemote<IPC::mojom::AssociatedInterfaceVendor> vendor;
  proxy()->GetRemoteAssociatedInterface(
      vendor.BindNewEndpointAndPassReceiver());
  mojo::AssociatedRemote<IPC::mojom::SimpleTestDriver> tester;
  vendor->GetTestInterface(tester.BindNewEndpointAndPassReceiver());
  base::RunLoop run_loop;
  tester.set_disconnect_handler(run_loop.QuitClosure());
  run_loop.Run();

  tester.reset();
  proxy()->GetRemoteAssociatedInterface(
      tester.BindNewEndpointAndPassReceiver());
  EXPECT_TRUE(WaitForClientShutdown());
  DestroyProxy();
}

class AssociatedInterfaceDroppingListener : public IPC::Listener {
 public:
  AssociatedInterfaceDroppingListener(base::OnceClosure callback)
      : callback_(std::move(callback)) {}

  void OnAssociatedInterfaceRequest(
      const std::string& interface_name,
      mojo::ScopedInterfaceEndpointHandle handle) override {
    if (interface_name == IPC::mojom::SimpleTestDriver::Name_)
      std::move(callback_).Run();
  }

 private:
  base::OnceClosure callback_;
};

DEFINE_IPC_CHANNEL_MOJO_TEST_CLIENT_WITH_CUSTOM_FIXTURE(DropAssociatedRequest,
                                                        ChannelProxyClient) {
  base::RunLoop run_loop;
  AssociatedInterfaceDroppingListener listener(run_loop.QuitClosure());
  CreateProxy(&listener);
  RunProxy();
  run_loop.Run();
  DestroyProxy();
}

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)

const base::ProcessId kMagicChildId = 54321;

class ListenerThatVerifiesPeerPid : public TestListenerBase {
 public:
  explicit ListenerThatVerifiesPeerPid(base::OnceClosure quit_closure)
      : TestListenerBase(std::move(quit_closure)) {}

  void OnChannelConnected(int32_t peer_pid) override {
    EXPECT_EQ(peer_pid, kMagicChildId);
    RunQuitClosure();
  }
};

// The global PID is only used on systems that use the zygote. Hence, this
// test is disabled on other platforms.
TEST_F(IPCChannelTest, VerifyGlobalPid) {
  Init("IPCChannelTestVerifyGlobalPidClient");

  base::RunLoop run_loop;
  ListenerThatVerifiesPeerPid listener(run_loop.QuitClosure());
  CreateChannel(&listener);
  ASSERT_TRUE(ConnectChannel());

  run_loop.Run();
  channel()->Close();

  EXPECT_TRUE(WaitForClientShutdown());
  DestroyChannel();
}

DEFINE_IPC_CHANNEL_MOJO_TEST_CLIENT(IPCChannelTestVerifyGlobalPidClient) {
  IPC::Channel::SetGlobalPid(kMagicChildId);

  base::RunLoop run_loop;
  ListenerThatQuits listener(run_loop.QuitClosure());
  Connect(&listener);

  run_loop.Run();

  Close();
}

#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)

class ListenerWithUrgentMessageAssociatedInterface
    : public IPC::mojom::InterfaceWithUrgentMethod,
      public IPC::Listener,
      public IPC::UrgentMessageObserver {
 public:
  explicit ListenerWithUrgentMessageAssociatedInterface(
      base::OnceClosure quit_closure)
      : quit_closure_(std::move(quit_closure)) {}

  ListenerWithUrgentMessageAssociatedInterface(
      const ListenerWithUrgentMessageAssociatedInterface&) = delete;
  ListenerWithUrgentMessageAssociatedInterface& operator=(
      const ListenerWithUrgentMessageAssociatedInterface&) = delete;

  ~ListenerWithUrgentMessageAssociatedInterface() override = default;

  uint32_t num_maybe_urgent_messages_received() const {
    return num_maybe_urgent_messages_received_;
  }

  uint32_t num_urgent_messages_received() const {
    return num_urgent_messages_received_;
  }

  uint32_t num_non_urgent_messages_received() const {
    return num_non_urgent_messages_received_;
  }

  uint32_t num_observer_urgent_messages_received() const {
    return num_observer_urgent_messages_received_.load(
        std::memory_order_relaxed);
  }

  uint32_t num_observer_urgent_messages_processed() const {
    return num_observer_urgent_messages_processed_.load(
        std::memory_order_relaxed);
  }

  bool was_process_callback_pending_during_ipc_dispatch() const {
    return was_process_callback_pending_during_ipc_dispatch_;
  }

 private:
  // IPC::mojom::InterfaceWithUrgentMethod:
  void MaybeUrgentMessage(bool is_urgent) override {
    ++num_maybe_urgent_messages_received_;
    if (!is_urgent) {
      return;
    }
    ++num_urgent_messages_received_;
    uint32_t received =
        num_observer_urgent_messages_received_.load(std::memory_order_relaxed);
    uint32_t processed =
        num_observer_urgent_messages_processed_.load(std::memory_order_relaxed);
    // The "processed" observer callback should run after the IPC is dispatched,
    // so there should always be at least one less processed callback here.
    was_process_callback_pending_during_ipc_dispatch_ =
        was_process_callback_pending_during_ipc_dispatch_ &&
        (processed < received);
  }

  void NonUrgentMessage() override { ++num_non_urgent_messages_received_; }

  void RequestQuit(RequestQuitCallback callback) override {
    std::move(quit_closure_).Run();
    std::move(callback).Run();
  }

  // IPC::Listener:
  void OnAssociatedInterfaceRequest(
      const std::string& interface_name,
      mojo::ScopedInterfaceEndpointHandle handle) override {
    CHECK(!receiver_.is_bound());
    CHECK_EQ(interface_name, IPC::mojom::InterfaceWithUrgentMethod::Name_);
    receiver_.Bind(
        mojo::PendingAssociatedReceiver<IPC::mojom::InterfaceWithUrgentMethod>(
            std::move(handle)));
  }

  // IPC::UrgentMessageObserver:
  void OnUrgentMessageReceived() override {
    std::atomic_fetch_add_explicit(&num_observer_urgent_messages_received_,
                                   uint32_t(1), std::memory_order_relaxed);
  }

  void OnUrgentMessageProcessed() override {
    std::atomic_fetch_add_explicit(&num_observer_urgent_messages_processed_,
                                   uint32_t(1), std::memory_order_relaxed);
  }

  base::OnceClosure quit_closure_;
  mojo::AssociatedReceiver<IPC::mojom::InterfaceWithUrgentMethod> receiver_{
      this};
  uint32_t num_maybe_urgent_messages_received_{0};
  uint32_t num_urgent_messages_received_{0};
  uint32_t num_non_urgent_messages_received_{0};
  std::atomic<uint32_t> num_observer_urgent_messages_received_{0};
  std::atomic<uint32_t> num_observer_urgent_messages_processed_{0};
  bool was_process_callback_pending_during_ipc_dispatch_{true};
};

TEST_F(IPCChannelProxyMojoTest, UrgentMessageObserver) {
  Init("UrgentMessageObserverClient");

  base::RunLoop run_loop;
  ListenerWithUrgentMessageAssociatedInterface listener(run_loop.QuitClosure());
  CreateProxy(&listener, /*urgent_message_observer=*/&listener);
  RunProxy();

  run_loop.Run();

  EXPECT_TRUE(WaitForClientShutdown());

  EXPECT_EQ(listener.num_maybe_urgent_messages_received(), 5u);
  EXPECT_EQ(listener.num_urgent_messages_received(), 3u);
  EXPECT_EQ(listener.num_non_urgent_messages_received(), 2u);

  EXPECT_EQ(listener.num_observer_urgent_messages_received(), 3u);
  EXPECT_EQ(listener.num_observer_urgent_messages_processed(), 3u);
  EXPECT_TRUE(listener.was_process_callback_pending_during_ipc_dispatch());

  DestroyProxy();
}

DEFINE_IPC_CHANNEL_MOJO_TEST_CLIENT_WITH_CUSTOM_FIXTURE(
    UrgentMessageObserverClient,
    ChannelProxyClient) {
  DummyListener listener;
  CreateProxy(&listener);
  RunProxy();

  mojo::AssociatedRemote<IPC::mojom::InterfaceWithUrgentMethod> remote;
  proxy()->GetRemoteAssociatedInterface(
      remote.BindNewEndpointAndPassReceiver());

  {
    mojo::UrgentMessageScope scope;
    remote->MaybeUrgentMessage(/*is_urgent=*/true);
  }
  remote->NonUrgentMessage();
  remote->MaybeUrgentMessage(/*is_urgent=*/false);
  {
    mojo::UrgentMessageScope scope;
    remote->MaybeUrgentMessage(/*is_urgent=*/true);
  }
  remote->NonUrgentMessage();
  remote->MaybeUrgentMessage(/*is_urgent=*/false);
  {
    mojo::UrgentMessageScope scope;
    remote->MaybeUrgentMessage(/*is_urgent=*/true);
  }

  base::RunLoop run_loop;
  remote->RequestQuit(run_loop.QuitClosure());
  run_loop.Run();

  DestroyProxy();
}

class ListenerWithDirectPingReceivers : public IPC::Listener,
                                        public IPC::mojom::PingReceiver,
                                        public IPC::mojom::Reflector {
 public:
  ListenerWithDirectPingReceivers() = default;
  ListenerWithDirectPingReceivers(const ListenerWithDirectPingReceivers&) =
      delete;
  ListenerWithDirectPingReceivers& operator=(
      const ListenerWithDirectPingReceivers&) = delete;
  ~ListenerWithDirectPingReceivers() override = default;

  const std::vector<std::string>& events() const { return events_; }

  void ClearReceivers() {
    ping_receivers_.Clear();
    reflector_receivers_.Clear();
  }

  void set_on_channel_error(base::OnceClosure on_channel_error) {
    on_channel_error_ = std::move(on_channel_error);
  }

  // IPC::Listener:
  void OnChannelError() override {
    if (on_channel_error_) {
      std::move(on_channel_error_).Run();
    }
  }

  void OnAssociatedInterfaceRequest(
      const std::string& interface_name,
      mojo::ScopedInterfaceEndpointHandle handle) override {
    if (interface_name == IPC::mojom::PingReceiver::Name_) {
      const size_t id = next_ping_id_++;
      events_.push_back(
          base::StrCat({"ping_request:", base::NumberToString(id)}));
      ping_receivers_.Add(
          this,
          mojo::PendingAssociatedReceiver<IPC::mojom::PingReceiver>(
              std::move(handle)),
          id);
      return;
    }

    if (interface_name == IPC::mojom::Reflector::Name_) {
      events_.push_back("reflector_request");
      reflector_receivers_.Add(
          this, mojo::PendingAssociatedReceiver<IPC::mojom::Reflector>(
                    std::move(handle)));
      return;
    }

    ADD_FAILURE() << "Unexpected interface request: " << interface_name;
  }

  // IPC::mojom::PingReceiver:
  void Ping(IPC::mojom::PingReceiver::PingCallback callback) override {
    events_.push_back(base::StrCat(
        {"ping:", base::NumberToString(ping_receivers_.current_context())}));
    std::move(callback).Run();
  }

  // IPC::mojom::Reflector:
  void Ping(const std::string& value,
            IPC::mojom::Reflector::PingCallback callback) override {
    events_.push_back(base::StrCat({"reflector_ping:", value}));
    std::move(callback).Run(value);
  }
  void SyncPing(const std::string& value, SyncPingCallback callback) override {
    NOTREACHED();
  }
  void Quit() override { NOTREACHED(); }

 private:
  size_t next_ping_id_ = 0;
  std::vector<std::string> events_;
  base::OnceClosure on_channel_error_;
  mojo::AssociatedReceiverSet<IPC::mojom::PingReceiver, size_t> ping_receivers_;
  mojo::AssociatedReceiverSet<IPC::mojom::Reflector> reflector_receivers_;
};

// Runs an in-process server and client `IPC::ChannelProxy` pair sharing a
// dedicated IO thread, with both proxies bound to the test's main thread.
class InProcessChannelProxyPair {
 public:
  InProcessChannelProxyPair() = default;
  InProcessChannelProxyPair(const InProcessChannelProxyPair&) = delete;
  InProcessChannelProxyPair& operator=(const InProcessChannelProxyPair&) =
      delete;
  ~InProcessChannelProxyPair() {
    client_proxy_.reset();
    server_proxy_.reset();
    server_listener_.ClearReceivers();
    io_thread_.Stop();
  }

  void StartAndConnect() {
    mojo::ScopedMessagePipeHandle client_handle = StartServerOnly();
    ASSERT_TRUE(client_handle.is_valid());
    client_proxy_ = std::make_unique<IPC::ChannelProxy>(
        &client_listener_, io_thread_.task_runner(),
        base::SingleThreadTaskRunner::GetCurrentDefault());
    client_proxy_->Init(std::move(client_handle), IPC::Channel::MODE_CLIENT,
                        /*create_pipe_now=*/true);
    connect_loop_.Run();
  }

  mojo::ScopedMessagePipeHandle StartServerOnly() {
    if (!io_thread_.StartWithOptions(
            base::Thread::Options(base::MessagePumpType::IO, 0))) {
      ADD_FAILURE() << "Failed to start IO thread";
      return {};
    }
    auto io_runner = io_thread_.task_runner();
    auto main_runner = base::SingleThreadTaskRunner::GetCurrentDefault();

    mojo::MessagePipe pipe;
    server_proxy_ = std::make_unique<IPC::ChannelProxy>(&server_listener_,
                                                        io_runner, main_runner);
    server_proxy_->Init(std::move(pipe.handle0), IPC::Channel::MODE_SERVER,
                        /*create_pipe_now=*/true);
    io_thread_.FlushForTesting();
    return std::move(pipe.handle1);
  }

  void FlushIoThread() {
    if (io_thread_.IsRunning()) {
      io_thread_.FlushForTesting();
    }
  }

  void SetOnServerError(base::OnceClosure on_server_error) {
    server_listener_.set_on_channel_error(std::move(on_server_error));
  }

  IPC::ChannelProxy* client_proxy() { return client_proxy_.get(); }
  scoped_refptr<base::SingleThreadTaskRunner> io_runner() const {
    return io_thread_.task_runner();
  }
  const std::vector<std::string>& server_events() const {
    return server_listener_.events();
  }

 private:
  ListenerWithDirectPingReceivers server_listener_;
  base::RunLoop connect_loop_;
  ListenerThatQuits client_listener_{connect_loop_.QuitClosure()};
  base::Thread io_thread_{"IPCChannelTestIO"};
  std::unique_ptr<IPC::ChannelProxy> server_proxy_;
  std::unique_ptr<IPC::ChannelProxy> client_proxy_;
};

void FlushTaskRunner(base::SingleThreadTaskRunner* runner) {
  base::RunLoop loop;
  runner->PostTask(FROM_HERE, loop.QuitClosure());
  loop.Run();
}

// Note: If `GetAssociatedInterface()` is sent after `Ping()`, the peer silently
// drops `Ping()` for an unknown endpoint ID, so ordering regressions in the
// `AssociatedInterfaceOrdering` tests below manifest as `RunLoop` timeouts.
TEST(IPCChannelAssociatedInterfaceTest,
     ProxyThreadPausedAssociatedInterfaceOrdering) {
  // Verify two `Pause()` -> `Unpause(/*flush=*/false)` -> preempt cycles
  // (matching `RenderProcessHostImpl`'s startup lifecycle) from the proxy
  // thread: paused interface requests and `Ping()` calls stay buffered while
  // preempting `Reflector` calls arrive first, then flush in exact
  // cross-interface FIFO.
  base::test::SingleThreadTaskEnvironment task_environment;
  InProcessChannelProxyPair pair;
  ASSERT_NO_FATAL_FAILURE(pair.StartAndConnect());

  std::vector<std::string> replies;
  base::RunLoop ping_loop;
  auto record_reply = [&](std::string tag) {
    replies.push_back(std::move(tag));
    if (replies.size() == 4) {
      ping_loop.Quit();
    }
  };

  mojo::AssociatedRemote<IPC::mojom::PingReceiver> remote1;
  mojo::AssociatedRemote<IPC::mojom::PingReceiver> remote2;
  mojo::AssociatedRemote<IPC::mojom::Reflector> reflector;

  // Cycle 1: pause, queue `remote1` request and `Ping()` on the proxy thread,
  // unpause without flushing, and preempt with a `Reflector` request and
  // `Ping()`.
  pair.client_proxy()->Pause();
  pair.client_proxy()->GetRemoteAssociatedInterface(
      remote1.BindNewEndpointAndPassReceiver());
  remote1->Ping(base::BindLambdaForTesting([&]() { record_reply("remote1"); }));
  pair.client_proxy()->Unpause(/*flush=*/false);
  pair.client_proxy()->GetRemoteAssociatedInterface(
      reflector.BindNewEndpointAndPassReceiver());
  reflector->Ping("cycle1",
                  base::BindLambdaForTesting(
                      [&](const std::string& reply) { record_reply(reply); }));

  // Cycle 2: re-pause, queue `remote2` request and `Ping()` behind `remote1`,
  // unpause without flushing, preempt with a second `Reflector::Ping()`, then
  // `Flush()`.
  pair.client_proxy()->Pause();
  pair.client_proxy()->GetRemoteAssociatedInterface(
      remote2.BindNewEndpointAndPassReceiver());
  remote2->Ping(base::BindLambdaForTesting([&]() { record_reply("remote2"); }));
  pair.client_proxy()->Unpause(/*flush=*/false);
  reflector->Ping("cycle2",
                  base::BindLambdaForTesting([&](const std::string& reply) {
                    record_reply(reply);
                    pair.client_proxy()->Flush();
                  }));
  ping_loop.Run();

  EXPECT_THAT(replies, ElementsAre("cycle1", "cycle2", "remote1", "remote2"));
  EXPECT_THAT(pair.server_events(),
              ElementsAre("reflector_request", "reflector_ping:cycle1",
                          "reflector_ping:cycle2", "ping_request:0", "ping:0",
                          "ping_request:1", "ping:1"));
}

// Verifies that requesting an associated interface on a two-thread
// `IPC::ChannelProxy` from its IO thread before `OnChannelOpened()` runs,
// followed by a posted post-connect `Ping()` without calling `Flush()`,
// preserves FIFO ordering.
TEST(IPCChannelAssociatedInterfaceTest,
     PreConnectRequestThenPostConnectCallWithoutFlush) {
  base::test::SingleThreadTaskEnvironment task_environment;
  auto main_runner = base::SingleThreadTaskRunner::GetCurrentDefault();

  InProcessChannelProxyPair server;
  mojo::ScopedMessagePipeHandle client_handle = server.StartServerOnly();
  ASSERT_TRUE(client_handle.is_valid());
  auto io_runner = server.io_runner();

  auto client_proxy = std::make_unique<IPC::ChannelProxy>(
      /*listener=*/nullptr, io_runner, main_runner);

  mojo::AssociatedRemote<IPC::mojom::PingReceiver> remote;
  base::WaitableEvent init_done;
  base::RunLoop ping_loop;
  auto quit_ping = ping_loop.QuitClosure();

  // Enqueue this IO-thread task ahead of `Init()`'s `OnChannelOpened()` task so
  // `GetRemoteAssociatedInterface()` runs pre-connect on the IO thread, then
  // post `Ping()` so it runs after connect without calling `Flush()` (an inline
  // pre-connect `Ping()` parks in `outgoing_messages_` and would hang without
  // `Flush()`).
  io_runner->PostTask(FROM_HERE, base::BindLambdaForTesting([&]() {
                        init_done.Wait();
                        client_proxy->GetRemoteAssociatedInterface(
                            remote.BindNewEndpointAndPassReceiver());
                        io_runner->PostTask(
                            FROM_HERE, base::BindLambdaForTesting([&]() {
                              remote->Ping(base::BindLambdaForTesting([&]() {
                                remote.reset();
                                quit_ping.Run();
                              }));
                            }));
                      }));

  client_proxy->Init(std::move(client_handle), IPC::Channel::MODE_CLIENT,
                     /*create_pipe_now=*/true);
  init_done.Signal();

  ping_loop.Run();

  EXPECT_THAT(server.server_events(), ElementsAre("ping_request:0", "ping:0"));

  // Flush `io_runner` before resetting `remote` and `client_proxy` so the
  // initial IO-thread task (and its `PostTask` of `Ping()`) has finished even
  // if `ping_loop` timed out, then flush again to drain teardown.
  server.FlushIoThread();
  io_runner->PostTask(FROM_HERE,
                      base::BindLambdaForTesting([&]() { remote.reset(); }));
  client_proxy.reset();
  server.FlushIoThread();
}

// Verifies proxy-thread cross-interface FIFO ordering on a two-thread
// `IPC::ChannelProxy`.
TEST(IPCChannelAssociatedInterfaceTest,
     ProxyThreadAssociatedInterfaceOrdering) {
  base::test::SingleThreadTaskEnvironment task_environment;
  InProcessChannelProxyPair pair;
  ASSERT_NO_FATAL_FAILURE(pair.StartAndConnect());

  std::vector<std::string> replies;
  base::RunLoop ping_loop;
  auto record_reply = [&](std::string tag) {
    replies.push_back(std::move(tag));
    if (replies.size() == 2) {
      ping_loop.Quit();
    }
  };

  mojo::AssociatedRemote<IPC::mojom::PingReceiver> remote1;
  mojo::AssociatedRemote<IPC::mojom::PingReceiver> remote2;

  pair.client_proxy()->GetRemoteAssociatedInterface(
      remote1.BindNewEndpointAndPassReceiver());
  remote1->Ping(base::BindLambdaForTesting([&]() { record_reply("remote1"); }));
  pair.client_proxy()->GetRemoteAssociatedInterface(
      remote2.BindNewEndpointAndPassReceiver());
  remote2->Ping(base::BindLambdaForTesting([&]() { record_reply("remote2"); }));

  ping_loop.Run();

  EXPECT_THAT(replies, ElementsAre("remote1", "remote2"));
  EXPECT_THAT(pair.server_events(), ElementsAre("ping_request:0", "ping:0",
                                                "ping_request:1", "ping:1"));
}

// Verifies that requests forwarded through the thread-safe channel of an
// unconnected `IPC::Channel` are dropped (both before and after `Close()`) and
// their remotes disconnect when the `Channel` is destroyed.
TEST(IPCChannelAssociatedInterfaceTest, ThreadSafeChannelCloseWithoutConnect) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::IO);
  auto io_runner = base::SingleThreadTaskRunner::GetCurrentDefault();

  mojo::MessagePipe pipe;
  DummyListener listener;
  auto channel =
      IPC::Channel::Create(std::move(pipe.handle0), IPC::Channel::MODE_CLIENT,
                           &listener, io_runner, io_runner);
  std::unique_ptr<mojo::ThreadSafeForwarder<IPC::mojom::Channel>>
      thread_safe_channel = channel->CreateThreadSafeChannel();

  base::RunLoop disconnect_loop;
  bool remote_disconnected = false;
  bool post_close_disconnected = false;
  auto maybe_quit = [&]() {
    if (remote_disconnected && post_close_disconnected) {
      disconnect_loop.Quit();
    }
  };

  mojo::AssociatedRemote<IPC::mojom::PingReceiver> remote;
  thread_safe_channel->proxy().GetAssociatedInterface(
      remote.BindNewEndpointAndPassReceiver());
  remote.set_disconnect_handler(base::BindLambdaForTesting([&]() {
    remote_disconnected = true;
    maybe_quit();
  }));
  // Flush `io_runner` so the `ForwardMessage()` task runs against the live
  // unconnected `Channel` before `Close()`.
  FlushTaskRunner(io_runner.get());
  EXPECT_FALSE(remote_disconnected);

  channel->Close();

  // Post-`Close()` calls must not crash and must stay connected until the
  // channel is destroyed.
  mojo::AssociatedRemote<IPC::mojom::PingReceiver> post_close_remote;
  thread_safe_channel->proxy().GetAssociatedInterface(
      post_close_remote.BindNewEndpointAndPassReceiver());
  post_close_remote.set_disconnect_handler(base::BindLambdaForTesting([&]() {
    post_close_disconnected = true;
    maybe_quit();
  }));
  // Flush `io_runner` so the post-`Close()` `ForwardMessage()` task runs
  // against the live closed `Channel` before destruction.
  FlushTaskRunner(io_runner.get());
  EXPECT_FALSE(remote_disconnected);
  EXPECT_FALSE(post_close_disconnected);

  thread_safe_channel.reset();
  channel.reset();
  disconnect_loop.Run();

  EXPECT_TRUE(remote_disconnected);
  EXPECT_TRUE(post_close_disconnected);
}

// Verifies that queueing a pre-connect request and call on a two-thread
// `IPC::ChannelProxy` from its IO thread before `OnChannelOpened()` runs,
// followed by `Close()` queued behind `OnChannelOpened()`, cleanly disconnects
// the remote without hanging.
TEST(IPCChannelAssociatedInterfaceTest,
     PreConnectChannelProxyCloseQueuedBehindConnect) {
  base::test::SingleThreadTaskEnvironment task_environment;
  auto main_runner = base::SingleThreadTaskRunner::GetCurrentDefault();
  base::Thread io_thread("IPCChannelPreConnectCloseIO");
  ASSERT_TRUE(io_thread.StartWithOptions(
      base::Thread::Options(base::MessagePumpType::IO, 0)));
  auto io_runner = io_thread.task_runner();

  mojo::MessagePipe pipe;
  auto proxy = std::make_unique<IPC::ChannelProxy>(/*listener=*/nullptr,
                                                   io_runner, main_runner);

  mojo::AssociatedRemote<IPC::mojom::PingReceiver> remote;
  base::WaitableEvent init_done;
  base::RunLoop disconnect_loop;
  auto quit_disconnect = disconnect_loop.QuitClosure();

  // Enqueue this IO-thread task ahead of `Init()`'s `OnChannelOpened()` task so
  // `GetRemoteAssociatedInterface()` and `Ping()` run pre-connect on
  // `io_runner` (buffering `Ping()` into `outgoing_messages_` while
  // `connector_` is null), while `Close()` is queued behind `OnChannelOpened()`
  // from the proxy thread.
  io_runner->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        init_done.Wait();
        proxy->GetRemoteAssociatedInterface(
            remote.BindNewEndpointAndPassReceiver());
        remote.set_disconnect_handler(base::BindLambdaForTesting([&]() {
          remote.reset();
          quit_disconnect.Run();
        }));
        remote->Ping(base::DoNothing());
      }));

  proxy->Init(std::move(pipe.handle0), IPC::Channel::MODE_CLIENT,
              /*create_pipe_now=*/true);
  proxy->Close();
  init_done.Signal();
  disconnect_loop.Run();

  // Flush `io_runner` before resetting `remote` and `proxy` so the IO-thread
  // task above has finished even if `disconnect_loop` timed out.
  io_thread.FlushForTesting();
  io_runner->PostTask(FROM_HERE,
                      base::BindLambdaForTesting([&]() { remote.reset(); }));
  proxy.reset();
  io_thread.Stop();
}

// Verifies that closing a `Pause()`d `IPC::ChannelProxy` with queued
// associated interface requests and calls (without ever calling `Unpause()` or
// `Flush()`, matching renderer fast-shutdown before `OnProcessLaunched()`)
// cleanly disconnects the remote without delivering the queued calls.
TEST(IPCChannelAssociatedInterfaceTest,
     ClosePausedChannelProxyWithQueuedCalls) {
  base::test::SingleThreadTaskEnvironment task_environment;
  InProcessChannelProxyPair pair;
  ASSERT_NO_FATAL_FAILURE(pair.StartAndConnect());

  base::RunLoop disconnect_loop;
  base::RunLoop server_error_loop;
  pair.SetOnServerError(server_error_loop.QuitClosure());
  mojo::AssociatedRemote<IPC::mojom::PingReceiver> remote;
  pair.client_proxy()->Pause();
  pair.client_proxy()->GetRemoteAssociatedInterface(
      remote.BindNewEndpointAndPassReceiver());
  remote.set_disconnect_handler(disconnect_loop.QuitClosure());
  remote->Ping(base::BindLambdaForTesting([]() {
    ADD_FAILURE() << "Paused call should not be delivered after Close()";
  }));

  pair.client_proxy()->Close();
  disconnect_loop.Run();
  // Wait for the server to observe peer closure (ordered after any messages
  // that could have been written before `Close()`).
  server_error_loop.Run();

  EXPECT_THAT(pair.server_events(), IsEmpty());
}

// Verifies that `ChannelProxy::Unpause(/*flush=*/true)` flushes paused
// associated interface requests and calls in FIFO order ahead of subsequent
// calls without requiring a separate `Flush()` (guarding against flushing while
// `paused_` is still set).
TEST(IPCChannelAssociatedInterfaceTest, UnpauseWithFlushDeliversQueuedCalls) {
  base::test::SingleThreadTaskEnvironment task_environment;
  InProcessChannelProxyPair pair;
  ASSERT_NO_FATAL_FAILURE(pair.StartAndConnect());

  std::vector<std::string> replies;
  base::RunLoop ping_loop;
  auto record_reply = [&](std::string tag) {
    replies.push_back(std::move(tag));
    if (replies.size() == 2) {
      ping_loop.Quit();
    }
  };

  mojo::AssociatedRemote<IPC::mojom::PingReceiver> remote;
  mojo::AssociatedRemote<IPC::mojom::Reflector> reflector;

  pair.client_proxy()->Pause();
  pair.client_proxy()->GetRemoteAssociatedInterface(
      remote.BindNewEndpointAndPassReceiver());
  remote->Ping(base::BindLambdaForTesting([&]() { record_reply("remote"); }));

  pair.client_proxy()->Unpause(/*flush=*/true);
  pair.client_proxy()->GetRemoteAssociatedInterface(
      reflector.BindNewEndpointAndPassReceiver());
  reflector->Ping("after",
                  base::BindLambdaForTesting(
                      [&](const std::string& reply) { record_reply(reply); }));

  ping_loop.Run();

  EXPECT_THAT(replies, ElementsAre("remote", "after"));
  EXPECT_THAT(pair.server_events(),
              ElementsAre("ping_request:0", "ping:0", "reflector_request",
                          "reflector_ping:after"));
}

// Issues a `PingReceiver` request from both the current thread and `io_runner`,
// verifying that both remotes receive disconnect notifications.
void ExpectDisconnectFromMainAndIo(
    base::RepeatingCallback<void(
        mojo::PendingAssociatedReceiver<IPC::mojom::PingReceiver>)> request_fn,
    scoped_refptr<base::SingleThreadTaskRunner> io_runner) {
  base::RunLoop main_disconnect_loop;
  mojo::AssociatedRemote<IPC::mojom::PingReceiver> main_remote;
  request_fn.Run(main_remote.BindNewEndpointAndPassReceiver());
  main_remote.set_disconnect_handler(main_disconnect_loop.QuitClosure());
  main_disconnect_loop.Run();
  main_remote.reset();

  base::RunLoop io_disconnect_loop;
  mojo::AssociatedRemote<IPC::mojom::PingReceiver> io_remote;
  io_runner->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        request_fn.Run(io_remote.BindNewEndpointAndPassReceiver());
        io_remote.set_disconnect_handler(base::BindLambdaForTesting([&]() {
          io_remote.reset();
          io_disconnect_loop.Quit();
        }));
      }));
  io_disconnect_loop.Run();
}

// Verifies that calling `ChannelProxy::GetRemoteAssociatedInterface()` after
// `ChannelProxy::Close()` destroys the underlying `Channel` (from either the
// proxy thread or the IPC thread) does not dereference a dangling group
// controller (catching UAF under ASan) and delivers clean disconnect
// notifications.
TEST(IPCChannelAssociatedInterfaceTest,
     ChannelProxyGetRemoteAssociatedInterfaceAfterClose) {
  base::test::SingleThreadTaskEnvironment task_environment;
  auto main_runner = base::SingleThreadTaskRunner::GetCurrentDefault();
  base::Thread io_thread("IPCChannelProxyPostCloseIO");
  ASSERT_TRUE(io_thread.StartWithOptions(
      base::Thread::Options(base::MessagePumpType::IO, 0)));
  auto io_runner = io_thread.task_runner();

  mojo::MessagePipe pipe;
  auto proxy = std::make_unique<IPC::ChannelProxy>(/*listener=*/nullptr,
                                                   io_runner, main_runner);
  proxy->Init(std::move(pipe.handle0), IPC::Channel::MODE_CLIENT,
              /*create_pipe_now=*/true);
  proxy->Close();

  // Wait for `Context::OnChannelClosed()` to run on `io_runner`, destroying
  // `Channel` and `MojoBootstrapImpl` while `ChannelProxy` remains alive.
  io_thread.FlushForTesting();

  ExpectDisconnectFromMainAndIo(
      base::BindLambdaForTesting(
          [&](mojo::PendingAssociatedReceiver<IPC::mojom::PingReceiver> r) {
            proxy->GetRemoteAssociatedInterface(std::move(r));
          }),
      io_runner);

  proxy.reset();

  // Wait for `Context` and controller teardown on `io_runner` before stopping.
  io_thread.FlushForTesting();
  io_thread.Stop();
}

// Verifies that a `ThreadSafeForwarder` returned by
// `Channel::CreateThreadSafeChannel()` safely outlives `Channel` destruction
// (catching UAF under ASan) and cleanly disconnects requests issued from both
// off-thread and the IO thread.
TEST(IPCChannelAssociatedInterfaceTest, ThreadSafeChannelOutlivesChannel) {
  base::test::SingleThreadTaskEnvironment task_environment;
  base::Thread io_thread("IPCChannelOutlivesIO");
  ASSERT_TRUE(io_thread.StartWithOptions(
      base::Thread::Options(base::MessagePumpType::IO, 0)));
  auto io_runner = io_thread.task_runner();

  mojo::MessagePipe pipe;
  DummyListener listener;
  std::unique_ptr<mojo::ThreadSafeForwarder<IPC::mojom::Channel>>
      thread_safe_channel;

  struct DummyUrgentMessageObserver : public IPC::UrgentMessageObserver {
    void OnUrgentMessageReceived() override {}
    void OnUrgentMessageProcessed() override {}
  };

  io_runner->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        auto urgent_observer = std::make_unique<DummyUrgentMessageObserver>();
        auto channel = IPC::Channel::Create(std::move(pipe.handle0),
                                            IPC::Channel::MODE_CLIENT,
                                            &listener, io_runner, io_runner);
        channel->SetUrgentMessageObserver(urgent_observer.get());
        EXPECT_TRUE(channel->Connect());
        thread_safe_channel = channel->CreateThreadSafeChannel();
        channel.reset();
        // Destroy the observer while `thread_safe_channel`
        // still retains the controller to verify `ShutDown()`
        // cleared `urgent_message_observer_`.
        urgent_observer.reset();
      }));
  io_thread.FlushForTesting();

  ExpectDisconnectFromMainAndIo(
      base::BindLambdaForTesting(
          [&](mojo::PendingAssociatedReceiver<IPC::mojom::PingReceiver> r) {
            thread_safe_channel->proxy().GetAssociatedInterface(std::move(r));
          }),
      io_runner);

  // Dropping the final proxy ref from the main thread must not crash when
  // `AssociatedGroupController::Release()` bounces teardown to `io_runner`.
  thread_safe_channel.reset();

  io_thread.FlushForTesting();
  io_thread.Stop();
}

}  // namespace
}  // namespace ipc_channel_mojo_unittest
