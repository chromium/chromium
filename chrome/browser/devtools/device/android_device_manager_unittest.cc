// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/devtools/device/android_device_manager.h"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/bind_post_task.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/task_environment.h"
#include "base/threading/thread_restrictions.h"
#include "content/public/test/browser_task_environment.h"
#include "net/base/address_list.h"
#include "net/base/completion_once_callback.h"
#include "net/base/host_port_pair.h"
#include "net/base/io_buffer.h"
#include "net/base/ip_address.h"
#include "net/base/ip_endpoint.h"
#include "net/base/net_errors.h"
#include "net/log/net_log_with_source.h"
#include "net/socket/next_proto.h"
#include "net/socket/socket_test_util.h"
#include "net/socket/stream_socket.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

class ThreadCheckingStreamSocket : public net::StreamSocket {
 public:
  using OnWriteCallback =
      base::RepeatingCallback<void(std::string, bool on_creation_thread)>;

  explicit ThreadCheckingStreamSocket(
      base::OnceCallback<void(bool on_creation_thread)> on_destroyed,
      OnWriteCallback on_write = base::DoNothing())
      : creation_task_runner_(
            base::SingleThreadTaskRunner::GetCurrentDefault()),
        on_destroyed_(std::move(on_destroyed)),
        on_write_(std::move(on_write)) {}

  ~ThreadCheckingStreamSocket() override {
    std::move(on_destroyed_)
        .Run(creation_task_runner_->BelongsToCurrentThread());
  }

  // net::StreamSocket implementation.
  int Read(net::IOBuffer* buf,
           int buf_len,
           net::CompletionOnceCallback callback) override {
    EXPECT_TRUE(creation_task_runner_->BelongsToCurrentThread());
    return net::ERR_IO_PENDING;
  }

  int Write(
      net::IOBuffer* buf,
      int buf_len,
      net::CompletionOnceCallback callback,
      const net::NetworkTrafficAnnotationTag& traffic_annotation) override {
    bool on_creation_thread = creation_task_runner_->BelongsToCurrentThread();
    EXPECT_TRUE(on_creation_thread);
    on_write_.Run(std::string(buf->data(), buf_len), on_creation_thread);
    return buf_len;
  }

  int SetReceiveBufferSize(int32_t size) override {
    return net::ERR_NOT_IMPLEMENTED;
  }
  int SetSendBufferSize(int32_t size) override {
    return net::ERR_NOT_IMPLEMENTED;
  }
  int Connect(net::CompletionOnceCallback callback) override { return net::OK; }
  void Disconnect() override {}
  bool IsConnected() const override { return true; }
  bool IsConnectedAndIdle() const override { return false; }
  int GetPeerAddress(net::IPEndPoint* address) const override {
    return net::ERR_NOT_IMPLEMENTED;
  }
  int GetLocalAddress(net::IPEndPoint* address) const override {
    return net::ERR_NOT_IMPLEMENTED;
  }
  const net::NetLogWithSource& NetLog() const override { return net_log_; }
  bool WasEverUsed() const override { return true; }
  net::NextProto GetNegotiatedProtocol() const override {
    return net::NextProto::kProtoUnknown;
  }
  bool GetSSLInfo(net::SSLInfo* ssl_info) override { return false; }
  int64_t GetTotalReceivedBytes() const override { return 0; }
  void ApplySocketTag(const net::SocketTag& tag) override {}

 private:
  scoped_refptr<base::SingleThreadTaskRunner> creation_task_runner_;
  base::OnceCallback<void(bool on_creation_thread)> on_destroyed_;
  OnWriteCallback on_write_;
  net::NetLogWithSource net_log_;
};

class UpgradeFakeDeviceProvider : public AndroidDeviceManager::DeviceProvider {
 public:
  UpgradeFakeDeviceProvider(
      scoped_refptr<base::SingleThreadTaskRunner> ui_task_runner,
      base::OnceCallback<void(bool on_creation_thread)> on_socket_destroyed,
      ThreadCheckingStreamSocket::OnWriteCallback on_socket_write =
          base::DoNothing(),
      bool defer_upgrade = false,
      std::string body_head = std::string())
      : ui_task_runner_(std::move(ui_task_runner)),
        on_socket_destroyed_(std::move(on_socket_destroyed)),
        on_socket_write_(std::move(on_socket_write)),
        defer_upgrade_(defer_upgrade),
        body_head_(std::move(body_head)) {}

  void QueryDevices(SerialsCallback callback) override {
    adb_task_runner_ = base::SingleThreadTaskRunner::GetCurrentDefault();
    std::move(callback).Run(
        {{"MockSerial", AndroidDeviceManager::DeviceInfo::kConnected}});
  }

  void QueryDeviceInfo(const std::string& serial,
                       DeviceInfoCallback callback) override {}

  void OpenSocket(const std::string& serial,
                  const std::string& socket_name,
                  SocketCallback callback) override {}

  void HttpUpgrade(
      const std::string& serial,
      const std::string& socket_name,
      const std::string& path,
      const std::string& extensions,
      AndroidDeviceManager::HttpUpgradeCallback callback) override {
    EXPECT_EQ(adb_task_runner_,
              base::SingleThreadTaskRunner::GetCurrentDefault());
    if (defer_upgrade_) {
      deferred_callback_ = std::move(callback);
      upgrade_event_.Signal();
      return;
    }
    CompleteUpgrade(std::move(callback));
    upgrade_event_.Signal();
  }

  void WaitForUpgradeEvent() {
    base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
    upgrade_event_.Wait();
  }

  void CompleteDeferredUpgrade() {
    adb_task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&UpgradeFakeDeviceProvider::CompleteDeferredOnAdbThread,
                       this));
  }

  void FlushAdbThread() {
    if (!adb_task_runner_) {
      return;
    }
    base::RunLoop loop;
    adb_task_runner_->PostTaskAndReply(FROM_HERE, base::DoNothing(),
                                       loop.QuitClosure());
    loop.Run();
  }

 private:
  ~UpgradeFakeDeviceProvider() override = default;

  void CompleteDeferredOnAdbThread() {
    ASSERT_TRUE(deferred_callback_);
    CompleteUpgrade(std::move(deferred_callback_));
  }

  void CompleteUpgrade(AndroidDeviceManager::HttpUpgradeCallback callback) {
    auto socket = std::make_unique<ThreadCheckingStreamSocket>(
        base::BindPostTask(ui_task_runner_, std::move(on_socket_destroyed_)),
        base::BindPostTask(ui_task_runner_, on_socket_write_));
    std::move(callback).Run(net::OK, /*extensions=*/"", body_head_,
                            std::move(socket));
  }

  scoped_refptr<base::SingleThreadTaskRunner> ui_task_runner_;
  scoped_refptr<base::SingleThreadTaskRunner> adb_task_runner_;
  base::OnceCallback<void(bool on_creation_thread)> on_socket_destroyed_;
  ThreadCheckingStreamSocket::OnWriteCallback on_socket_write_;
  bool defer_upgrade_;
  std::string body_head_;
  AndroidDeviceManager::HttpUpgradeCallback deferred_callback_;
  base::WaitableEvent upgrade_event_;
};

class FakeWebSocketDelegate
    : public AndroidDeviceManager::AndroidWebSocket::Delegate {
 public:
  explicit FakeWebSocketDelegate(
      base::OnceClosure on_frame = base::DoNothing(),
      base::OnceClosure on_closed = base::DoNothing())
      : on_frame_(std::move(on_frame)), on_closed_(std::move(on_closed)) {}

  void OnSocketOpened() override { events_.push_back("opened"); }

  void OnFrameRead(const std::string& message) override {
    events_.push_back("frame:" + message);
    if (on_frame_) {
      std::move(on_frame_).Run();
    }
  }

  void OnSocketClosed() override {
    events_.push_back("closed");
    if (on_closed_) {
      std::move(on_closed_).Run();
    }
  }

  const std::vector<std::string>& events() const { return events_; }

 private:
  std::vector<std::string> events_;
  base::OnceClosure on_frame_;
  base::OnceClosure on_closed_;
};

scoped_refptr<AndroidDeviceManager::Device> QuerySingleDevice(
    AndroidDeviceManager* manager,
    scoped_refptr<AndroidDeviceManager::DeviceProvider> provider) {
  manager->SetDeviceProviders({std::move(provider)});
  scoped_refptr<AndroidDeviceManager::Device> device;
  base::RunLoop loop;
  manager->QueryDevices(base::BindOnce(
      [](scoped_refptr<AndroidDeviceManager::Device>* out_device,
         base::OnceClosure quit, const AndroidDeviceManager::Devices& devices) {
        ASSERT_EQ(1u, devices.size());
        *out_device = devices[0];
        std::move(quit).Run();
      },
      &device, loop.QuitClosure()));
  loop.Run();
  return device;
}

class FakeDeviceProvider : public AndroidDeviceManager::DeviceProvider {
 public:
  void QueryDevices(SerialsCallback callback) override {}

  void QueryDeviceInfo(const std::string& serial,
                       DeviceInfoCallback callback) override {}

  void OpenSocket(const std::string& serial,
                  const std::string& socket_name,
                  SocketCallback callback) override {
    CreateMockAcceptSocket(std::move(callback));
  }

  void ReleaseDevice(const std::string& serial) override {}

 private:
  ~FakeDeviceProvider() override = default;

  void CreateMockAcceptSocket(SocketCallback callback) {
    net::StaticSocketDataProvider provider((base::span<net::MockRead>()),
                                           base::span<net::MockWrite>());
    provider.set_connect_data(net::MockConnect(net::SYNCHRONOUS, net::OK));
    auto mock_socket = std::make_unique<net::MockTCPClientSocket>(
        net::AddressList(), nullptr /*netlog*/, &provider);
    mock_socket->set_enable_read_if_ready(true);
    EXPECT_EQ(net::OK, mock_socket->Connect(base::DoNothing()));
    return std::move(callback).Run(net::OK, std::move(mock_socket));
  }
};

}  // namespace

TEST(AndroidDeviceManagerTest, SendJSONRequestTimesOutOnUnresponsiveSocket) {
  base::test::SingleThreadTaskEnvironment task_environment{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};

  int recorded_result;
  scoped_refptr<FakeDeviceProvider> fake_device_provider =
      base::MakeRefCounted<FakeDeviceProvider>();
  AndroidDeviceManager::CommandCallback callback =
      base::BindOnce([](int* out_result, int result,
                        const std::string& response) { *out_result = result; },
                     &recorded_result);

  fake_device_provider->SendJsonRequest("MockSerial", "MockSocket",
                                        "MockRequest", std::move(callback));
  task_environment.FastForwardBy(base::Seconds(2));

  EXPECT_EQ(net::ERR_TIMED_OUT, recorded_result);
}

// Regression test for https://crbug.com/585036856: verifies that destroying
// an AndroidWebSocket on the UI thread after DeviceProvider::HttpUpgrade has
// completed on Chrome_DevToolsADBThread (but before the UI thread processes
// callbacks) still destroys the net::StreamSocket on Chrome_DevToolsADBThread
// rather than on the UI thread.
TEST(AndroidDeviceManagerTest, WebSocketDestroyedBeforeUpgradeCallbackRuns) {
  content::BrowserTaskEnvironment task_environment;
  std::unique_ptr<AndroidDeviceManager> manager =
      AndroidDeviceManager::Create();

  bool destroyed_on_creation_thread = false;
  base::RunLoop destroyed_loop;
  auto provider = base::MakeRefCounted<UpgradeFakeDeviceProvider>(
      base::SingleThreadTaskRunner::GetCurrentDefault(),
      base::BindOnce(
          [](bool* out_on_creation_thread, base::OnceClosure quit,
             bool on_creation_thread) {
            *out_on_creation_thread = on_creation_thread;
            std::move(quit).Run();
          },
          &destroyed_on_creation_thread, destroyed_loop.QuitClosure()));

  scoped_refptr<AndroidDeviceManager::Device> device =
      QuerySingleDevice(manager.get(), provider);
  ASSERT_TRUE(device);

  FakeWebSocketDelegate delegate;
  std::unique_ptr<AndroidDeviceManager::AndroidWebSocket> web_socket =
      base::WrapUnique(
          device->CreateWebSocket("MockSocket", "/devtools/page/0", &delegate));
  provider->WaitForUpgradeEvent();

  // Destroy before pumping the UI thread so any UI-posted upgrade callback
  // carrying the StreamSocket is cancelled in the UI task queue.
  web_socket.reset();
  destroyed_loop.Run();

  EXPECT_TRUE(destroyed_on_creation_thread);
  EXPECT_TRUE(delegate.events().empty());

  device.reset();
  manager.reset();
  provider->FlushAdbThread();
}

// Regression test for https://crbug.com/585036856: verifies that destroying
// an AndroidWebSocket while DeviceProvider::HttpUpgrade is still in flight
// cancels the pending upgrade and destroys the net::StreamSocket on
// Chrome_DevToolsADBThread once the upgrade completes.
TEST(AndroidDeviceManagerTest, WebSocketDestroyedBeforeUpgradeCompletes) {
  content::BrowserTaskEnvironment task_environment;
  std::unique_ptr<AndroidDeviceManager> manager =
      AndroidDeviceManager::Create();

  bool destroyed_on_creation_thread = false;
  base::RunLoop destroyed_loop;
  auto provider = base::MakeRefCounted<UpgradeFakeDeviceProvider>(
      base::SingleThreadTaskRunner::GetCurrentDefault(),
      base::BindOnce(
          [](bool* out_on_creation_thread, base::OnceClosure quit,
             bool on_creation_thread) {
            *out_on_creation_thread = on_creation_thread;
            std::move(quit).Run();
          },
          &destroyed_on_creation_thread, destroyed_loop.QuitClosure()),
      /*on_socket_write=*/base::DoNothing(),
      /*defer_upgrade=*/true);

  scoped_refptr<AndroidDeviceManager::Device> device =
      QuerySingleDevice(manager.get(), provider);
  ASSERT_TRUE(device);

  FakeWebSocketDelegate delegate;
  std::unique_ptr<AndroidDeviceManager::AndroidWebSocket> web_socket =
      base::WrapUnique(
          device->CreateWebSocket("MockSocket", "/devtools/page/0", &delegate));
  provider->WaitForUpgradeEvent();

  // Tear down WebSocketImpl first, then complete the deferred upgrade on
  // Chrome_DevToolsADBThread sequenced after ~WebSocketImpl().
  web_socket.reset();
  provider->CompleteDeferredUpgrade();
  destroyed_loop.Run();

  // The cancelled upgrade must still release the socket on the ADB thread
  // without notifying the destroyed delegate.
  EXPECT_TRUE(destroyed_on_creation_thread);
  EXPECT_TRUE(delegate.events().empty());

  device.reset();
  manager.reset();
  provider->FlushAdbThread();
}

// Verifies the normal AndroidWebSocket lifecycle across the UI and
// Chrome_DevToolsADBThread threads: OnSocketOpened precedes OnFrameRead for
// initial body_head data, SendFrame writes on Chrome_DevToolsADBThread, and
// teardown destroys the net::StreamSocket on Chrome_DevToolsADBThread.
TEST(AndroidDeviceManagerTest, WebSocketOpenedReceivesAndSendsFrames) {
  content::BrowserTaskEnvironment task_environment;
  std::unique_ptr<AndroidDeviceManager> manager =
      AndroidDeviceManager::Create();

  bool destroyed_on_creation_thread = false;
  base::RunLoop destroyed_loop;
  bool write_on_creation_thread = false;
  std::string written_data;
  base::RunLoop write_loop;
  auto provider = base::MakeRefCounted<UpgradeFakeDeviceProvider>(
      base::SingleThreadTaskRunner::GetCurrentDefault(),
      base::BindOnce(
          [](bool* out_on_creation_thread, base::OnceClosure quit,
             bool on_creation_thread) {
            *out_on_creation_thread = on_creation_thread;
            std::move(quit).Run();
          },
          &destroyed_on_creation_thread, destroyed_loop.QuitClosure()),
      base::BindRepeating(
          [](std::string* out_data, bool* out_on_creation_thread,
             base::RepeatingClosure quit, std::string data,
             bool on_creation_thread) {
            if (out_data->empty()) {
              *out_data = std::move(data);
              *out_on_creation_thread = on_creation_thread;
              quit.Run();
            }
          },
          &written_data, &write_on_creation_thread, write_loop.QuitClosure()),
      /*defer_upgrade=*/false,
      // Unmasked server-to-client WebSocket FIN text frame with payload
      // "hello".
      /*body_head=*/std::string("\x81\x05hello", 7));

  scoped_refptr<AndroidDeviceManager::Device> device =
      QuerySingleDevice(manager.get(), provider);
  ASSERT_TRUE(device);

  base::RunLoop frame_loop;
  FakeWebSocketDelegate delegate(frame_loop.QuitClosure());
  std::unique_ptr<AndroidDeviceManager::AndroidWebSocket> web_socket =
      base::WrapUnique(
          device->CreateWebSocket("MockSocket", "/devtools/page/0", &delegate));
  frame_loop.Run();

  // OnSocketOpened must be delivered before the buffered body_head frame.
  EXPECT_EQ((std::vector<std::string>{"opened", "frame:hello"}),
            delegate.events());

  web_socket->SendFrame("world");
  write_loop.Run();

  // Writes must execute on Chrome_DevToolsADBThread where the socket lives.
  EXPECT_TRUE(write_on_creation_thread);
  EXPECT_FALSE(written_data.empty());

  web_socket.reset();
  destroyed_loop.Run();

  EXPECT_TRUE(destroyed_on_creation_thread);

  device.reset();
  manager.reset();
  provider->FlushAdbThread();
}
