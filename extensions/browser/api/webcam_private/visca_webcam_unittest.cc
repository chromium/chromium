// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/api/webcam_private/visca_webcam.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/values_test_util.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "components/keyed_service/core/keyed_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_task_environment.h"
#include "extensions/browser/api/api_resource_manager.h"
#include "extensions/browser/api/serial/serial_connection.h"
#include "extensions/browser/api/serial/serial_port_manager.h"
#include "extensions/browser/api/webcam_private/webcam_private_api.h"
#include "extensions/browser/api_test_utils.h"
#include "extensions/browser/api_unittest.h"
#include "extensions/browser/extension_function_dispatcher.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "mojo/public/cpp/system/simple_watcher.h"
#include "services/device/public/mojom/serial.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace extensions {

namespace {

using ::base::test::RunCallback;
using ::base::test::RunOnceCallback;
using ::testing::_;
using ::testing::DoAll;
using ::testing::Return;

constexpr char kFakeSerialPortPath[] = "/dev/ttyS0";

class MockSerialConnection : public SerialConnection {
 public:
  explicit MockSerialConnection() : SerialConnection("dummy_id") {
    InitSerialPortForTesting();
  }
  ~MockSerialConnection() override = default;

  MockSerialConnection(const MockSerialConnection&) = delete;
  MockSerialConnection& operator=(const MockSerialConnection&) = delete;

  MOCK_METHOD4(Open,
               void(api::SerialPortManager* port_manager,
                    const std::string& path,
                    const api::serial::ConnectionOptions& options,
                    OpenCompleteCallback callback));
  MOCK_METHOD1(StartPolling, void(const ReceiveEventCallback& callback));
  MOCK_METHOD2(Send,
               void(const std::vector<uint8_t>& data,
                    SendCompleteCallback callback));
};

// Minimal in-process VISCA serial port to exercise real SerialConnection Mojo
// data pipes in WebcamPrivateAPI tests.
class FakeViscaSerialPort : public device::mojom::SerialPort {
 public:
  FakeViscaSerialPort()
      : in_stream_watcher_(FROM_HERE,
                           mojo::SimpleWatcher::ArmingPolicy::MANUAL),
        out_stream_watcher_(FROM_HERE,
                            mojo::SimpleWatcher::ArmingPolicy::MANUAL) {}
  FakeViscaSerialPort(const FakeViscaSerialPort&) = delete;
  FakeViscaSerialPort& operator=(const FakeViscaSerialPort&) = delete;
  ~FakeViscaSerialPort() override = default;

  mojo::PendingRemote<device::mojom::SerialPort> Open(
      mojo::PendingRemote<device::mojom::SerialPortClient> client) {
    port_disconnected_ = false;
    client_.reset();
    receiver_.reset();
    in_stream_watcher_.Cancel();
    out_stream_watcher_.Cancel();
    in_stream_.reset();
    out_stream_.reset();
    rx_buffer_.clear();
    tx_queue_.clear();

    client_.Bind(std::move(client));
    auto remote = receiver_.BindNewPipeAndPassRemote();
    receiver_.set_disconnect_handler(base::BindOnce(
        &FakeViscaSerialPort::OnPortDisconnected, base::Unretained(this)));
    return remote;
  }

  void set_pause_write_consumption(bool pause) {
    writes_paused_ = pause;
    pause_after_next_byte_ = false;
    if (!pause && in_stream_) {
      in_stream_watcher_.ArmOrNotify();
    }
  }

  void PauseAfterNextWriteByte(base::OnceClosure on_paused) {
    pause_after_next_byte_ = true;
    on_write_paused_ = std::move(on_paused);
  }

  void set_fail_address_set(bool fail) { fail_address_set_ = fail; }
  bool port_disconnected() const { return port_disconnected_; }

  void WaitForPortDisconnected() {
    if (port_disconnected_) {
      return;
    }
    base::RunLoop loop;
    disconnect_closure_ = loop.QuitClosure();
    loop.Run();
  }

 private:
  void EnqueueResponse(base::span<const uint8_t> bytes) {
    tx_queue_.insert(tx_queue_.end(), bytes.begin(), bytes.end());
    if (out_stream_) {
      out_stream_watcher_.ArmOrNotify();
    }
  }

  void OnPortDisconnected() {
    port_disconnected_ = true;
    in_stream_watcher_.Cancel();
    in_stream_.reset();
    out_stream_watcher_.Cancel();
    out_stream_.reset();
    tx_queue_.clear();
    client_.reset();
    if (disconnect_closure_) {
      std::move(disconnect_closure_).Run();
    }
  }

  // device::mojom::SerialPort:
  void StartWriting(mojo::ScopedDataPipeConsumerHandle consumer) override {
    in_stream_watcher_.Cancel();
    in_stream_ = std::move(consumer);
    in_stream_watcher_.Watch(
        in_stream_.get(),
        MOJO_HANDLE_SIGNAL_READABLE | MOJO_HANDLE_SIGNAL_PEER_CLOSED,
        MOJO_TRIGGER_CONDITION_SIGNALS_SATISFIED,
        base::BindRepeating(&FakeViscaSerialPort::OnInStreamReadable,
                            base::Unretained(this)));
    if (!writes_paused_) {
      in_stream_watcher_.ArmOrNotify();
    }
  }

  void StartReading(mojo::ScopedDataPipeProducerHandle producer) override {
    out_stream_watcher_.Cancel();
    out_stream_ = std::move(producer);
    out_stream_watcher_.Watch(
        out_stream_.get(),
        MOJO_HANDLE_SIGNAL_WRITABLE | MOJO_HANDLE_SIGNAL_PEER_CLOSED,
        MOJO_TRIGGER_CONDITION_SIGNALS_SATISFIED,
        base::BindRepeating(&FakeViscaSerialPort::OnOutStreamWritable,
                            base::Unretained(this)));
    if (!tx_queue_.empty()) {
      out_stream_watcher_.ArmOrNotify();
    }
  }

  void Flush(device::mojom::SerialPortFlushMode mode,
             FlushCallback callback) override {
    std::move(callback).Run();
  }
  void Drain(DrainCallback callback) override { std::move(callback).Run(); }
  void GetControlSignals(GetControlSignalsCallback callback) override {
    std::move(callback).Run(device::mojom::SerialPortControlSignals::New());
  }
  void SetControlSignals(device::mojom::SerialHostControlSignalsPtr signals,
                         SetControlSignalsCallback callback) override {
    std::move(callback).Run(true);
  }
  void ConfigurePort(device::mojom::SerialConnectionOptionsPtr options,
                     ConfigurePortCallback callback) override {
    std::move(callback).Run(true);
  }
  void GetPortInfo(GetPortInfoCallback callback) override {
    std::move(callback).Run(device::mojom::SerialConnectionInfo::New());
  }
  void Close(bool flush, CloseCallback callback) override {
    OnPortDisconnected();
    std::move(callback).Run();
  }

  void OnInStreamReadable(MojoResult result,
                          const mojo::HandleSignalsState& state) {
    if (result != MOJO_RESULT_OK) {
      in_stream_watcher_.Cancel();
      in_stream_.reset();
      return;
    }
    if (writes_paused_) {
      return;
    }
    base::span<const uint8_t> buffer;
    result = in_stream_->BeginReadData(MOJO_READ_DATA_FLAG_NONE, buffer);
    if (result == MOJO_RESULT_SHOULD_WAIT) {
      in_stream_watcher_.ArmOrNotify();
      return;
    }
    if (result != MOJO_RESULT_OK) {
      in_stream_watcher_.Cancel();
      in_stream_.reset();
      return;
    }
    size_t to_consume = pause_after_next_byte_ ? 1u : buffer.size();
    for (size_t i = 0; i < to_consume; ++i) {
      rx_buffer_.push_back(buffer[i]);
      if (buffer[i] == 0xFF) {
        HandleViscaCommand(rx_buffer_);
        rx_buffer_.clear();
      }
    }
    in_stream_->EndReadData(to_consume);

    if (pause_after_next_byte_) {
      pause_after_next_byte_ = false;
      writes_paused_ = true;
      if (on_write_paused_) {
        std::move(on_write_paused_).Run();
      }
      return;
    }
    if (!writes_paused_ && in_stream_) {
      in_stream_watcher_.ArmOrNotify();
    }
  }

  void HandleViscaCommand(const std::vector<uint8_t>& command) {
    static constexpr uint8_t kSetAddressCmd[] = {0x88, 0x30, 0x01, 0xFF};
    static constexpr uint8_t kClearAllCmd[] = {0x88, 0x01, 0x00, 0x01, 0xFF};
    static constexpr uint8_t kGetPanTiltCmd[] = {0x81, 0x09, 0x06, 0x12, 0xFF};
    static constexpr uint8_t kGetZoomCmd[] = {0x81, 0x09, 0x04, 0x47, 0xFF};
    static constexpr uint8_t kGetFocusCmd[] = {0x81, 0x09, 0x04, 0x48, 0xFF};
    static constexpr uint8_t kAddressReply[] = {0x88, 0x30, 0x02, 0xFF};
    static constexpr uint8_t kClearAllReply[] = {0x88, 0x01, 0x00, 0x01, 0xFF};
    static constexpr uint8_t kPanTiltReply[] = {
        0x90, 0x50, 0x00, 0x00, 0x00, 0x0A, 0x00, 0x00, 0x01, 0x04, 0xFF};
    static constexpr uint8_t kZoomReply[] = {0x90, 0x50, 0x01, 0x02,
                                             0x03, 0x04, 0xFF};
    static constexpr uint8_t kFocusReply[] = {0x90, 0x50, 0x00, 0x01,
                                              0x00, 0x02, 0xFF};
    static constexpr uint8_t kErrorReply[] = {0x90, 0x60, 0x02, 0xFF};
    static constexpr uint8_t kAckAndCompletionReply[] = {0x90, 0x41, 0xFF,
                                                         0x90, 0x51, 0xFF};

    if (command == base::ToVector(kSetAddressCmd)) {
      EnqueueResponse(fail_address_set_
                          ? base::span<const uint8_t>(kErrorReply)
                          : base::span<const uint8_t>(kAddressReply));
    } else if (command == base::ToVector(kClearAllCmd)) {
      EnqueueResponse(kClearAllReply);
    } else if (command == base::ToVector(kGetPanTiltCmd)) {
      EnqueueResponse(kPanTiltReply);
    } else if (command == base::ToVector(kGetZoomCmd)) {
      EnqueueResponse(kZoomReply);
    } else if (command == base::ToVector(kGetFocusCmd)) {
      EnqueueResponse(kFocusReply);
    } else {
      EnqueueResponse(kAckAndCompletionReply);
    }
  }

  void OnOutStreamWritable(MojoResult result,
                           const mojo::HandleSignalsState& state) {
    if (result != MOJO_RESULT_OK) {
      out_stream_watcher_.Cancel();
      out_stream_.reset();
      return;
    }
    if (tx_queue_.empty()) {
      return;
    }
    size_t written = 0;
    result =
        out_stream_->WriteData(tx_queue_, MOJO_WRITE_DATA_FLAG_NONE, written);
    if (result == MOJO_RESULT_SHOULD_WAIT) {
      out_stream_watcher_.ArmOrNotify();
      return;
    }
    if (result != MOJO_RESULT_OK) {
      out_stream_watcher_.Cancel();
      out_stream_.reset();
      return;
    }
    tx_queue_.erase(tx_queue_.begin(), tx_queue_.begin() + written);
    if (!tx_queue_.empty()) {
      out_stream_watcher_.ArmOrNotify();
    }
  }

  mojo::Receiver<device::mojom::SerialPort> receiver_{this};
  mojo::Remote<device::mojom::SerialPortClient> client_;
  mojo::ScopedDataPipeConsumerHandle in_stream_;
  mojo::SimpleWatcher in_stream_watcher_;
  mojo::ScopedDataPipeProducerHandle out_stream_;
  mojo::SimpleWatcher out_stream_watcher_;
  std::vector<uint8_t> rx_buffer_;
  std::vector<uint8_t> tx_queue_;
  bool writes_paused_ = false;
  bool pause_after_next_byte_ = false;
  bool fail_address_set_ = false;
  bool port_disconnected_ = false;
  base::OnceClosure on_write_paused_;
  base::OnceClosure disconnect_closure_;
};

class FakeSerialPortManager : public device::mojom::SerialPortManager {
 public:
  explicit FakeSerialPortManager(FakeViscaSerialPort* port)
      : token_(base::UnguessableToken::Create()), port_(port) {}
  FakeSerialPortManager(const FakeSerialPortManager&) = delete;
  FakeSerialPortManager& operator=(const FakeSerialPortManager&) = delete;
  ~FakeSerialPortManager() override = default;

  void Bind(mojo::PendingReceiver<device::mojom::SerialPortManager> receiver) {
    receivers_.Add(this, std::move(receiver));
  }

  void SetClient(mojo::PendingRemote<device::mojom::SerialPortManagerClient>
                     client) override {}

  void GetDevices(bool allow_bluetooth_system_prompt,
                  GetDevicesCallback callback) override {
    std::vector<device::mojom::SerialPortInfoPtr> devices;
    auto info = device::mojom::SerialPortInfo::New();
    info->token = token_;
    info->path = base::FilePath(kFakeSerialPortPath);
    devices.push_back(std::move(info));
    std::move(callback).Run(std::move(devices));
  }

  void OpenPort(
      const base::UnguessableToken& token,
      bool use_alternate_path,
      device::mojom::SerialConnectionOptionsPtr options,
      mojo::PendingRemote<device::mojom::SerialPortClient> client,
      mojo::PendingRemote<device::mojom::SerialPortConnectionWatcher> watcher,
      OpenPortCallback callback) override {
    if (token != token_) {
      std::move(callback).Run(mojo::NullRemote());
      return;
    }
    std::move(callback).Run(port_->Open(std::move(client)));
  }

 private:
  base::UnguessableToken token_;
  raw_ptr<FakeViscaSerialPort> port_;
  mojo::ReceiverSet<device::mojom::SerialPortManager> receivers_;
};

}  // namespace

class ViscaWebcamTest : public testing::Test {
 protected:
  ViscaWebcamTest() {
    webcam_ = new ViscaWebcam;
    webcam_->OpenForTesting(std::make_unique<MockSerialConnection>());
  }
  ~ViscaWebcamTest() override {}

  Webcam* webcam() { return webcam_.get(); }

  MockSerialConnection* serial_connection() {
    return static_cast<MockSerialConnection*>(
        webcam_->GetSerialConnectionForTesting());
  }

  void ResetWebcam() { webcam_.reset(); }

 private:
  content::BrowserTaskEnvironment task_environment_;
  scoped_refptr<ViscaWebcam> webcam_;
};

class ViscaWebcamApiTest : public ApiUnitTest {
 protected:
  void SetUp() override {
    ApiUnitTest::SetUp();
    ApiResourceManager<SerialConnection>::GetFactoryInstance()
        ->SetTestingFactory(
            browser_context(),
            base::BindRepeating([](content::BrowserContext* context)
                                    -> std::unique_ptr<KeyedService> {
              return std::make_unique<ApiResourceManager<SerialConnection>>(
                  context);
            }));
    api::SerialPortManager::GetFactoryInstance()->SetTestingFactory(
        browser_context(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<api::SerialPortManager>(context);
        }));
    WebcamPrivateAPI::GetFactoryInstance()->SetTestingFactory(
        browser_context(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<WebcamPrivateAPI>(context);
        }));
    fake_port_ = std::make_unique<FakeViscaSerialPort>();
    port_manager_ = std::make_unique<FakeSerialPortManager>(fake_port_.get());
    api::SerialPortManager::OverrideBinderForTesting(base::BindRepeating(
        &FakeSerialPortManager::Bind, base::Unretained(port_manager_.get())));
  }

  void TearDown() override {
    api::SerialPortManager::OverrideBinderForTesting(base::NullCallback());
    ApiUnitTest::TearDown();
    port_manager_.reset();
    fake_port_.reset();
  }

  std::string OpenSerialWebcam() {
    auto open_fn =
        base::MakeRefCounted<WebcamPrivateOpenSerialWebcamFunction>();
    std::optional<base::Value> result = RunFunctionAndReturnValue(
        open_fn, base::StringPrintf("[\"%s\", {\"protocol\": \"visca\"}]",
                                    kFakeSerialPortPath));
    return (result && result->is_string()) ? result->GetString()
                                           : std::string();
  }

  std::unique_ptr<FakeViscaSerialPort> fake_port_;
  std::unique_ptr<FakeSerialPortManager> port_manager_;
};

TEST_F(ViscaWebcamTest, Zoom) {
  // Check getting the zoom.
  const uint8_t kGetZoomCommand[] = {0x81, 0x09, 0x04, 0x47, 0xFF};
  const uint8_t kGetZoomResponse[] = {0x00, 0x50, 0x01, 0x02, 0x03, 0x04, 0xFF};

  EXPECT_CALL(*serial_connection(), Send(base::ToVector(kGetZoomCommand), _))
      .WillOnce(RunOnceCallback<1>(sizeof(kGetZoomCommand),
                                   api::serial::SendError::kNone));
  EXPECT_CALL(*serial_connection(), StartPolling(_))
      .WillOnce(RunCallback<0>(base::ToVector(kGetZoomResponse),
                               api::serial::ReceiveError::kNone));

  {
    base::RunLoop loop;
    webcam()->GetZoom(base::BindLambdaForTesting(
        [&](bool success, int value, int min_value, int max_value) {
          EXPECT_TRUE(success);
          EXPECT_EQ(0x1234, value);

          // TODO(pbos): min/max values aren't currently supported. These
          // expectations should be updated when we do.
          EXPECT_EQ(0, min_value);
          EXPECT_EQ(0, max_value);

          loop.Quit();
        }));
    loop.Run();
  }

  // Check setting the zoom.
  static constexpr uint8_t kSetZoomCommand[] = {0x81, 0x01, 0x04, 0x47, 0x06,
                                                0x02, 0x05, 0x03, 0xFF};
  // Note: this is a valid, but empty value because nothing is checking it.
  static constexpr uint8_t kSetZoomResponse[] = {0x00, 0x50, 0x00, 0x00,
                                                 0x00, 0x00, 0xFF};

  EXPECT_CALL(*serial_connection(), Send(base::ToVector(kSetZoomCommand), _))
      .WillOnce(RunOnceCallback<1>(sizeof(kSetZoomCommand),
                                   api::serial::SendError::kNone));
  EXPECT_CALL(*serial_connection(), StartPolling(_))
      .WillOnce(RunCallback<0>(base::ToVector(kSetZoomResponse),
                               api::serial::ReceiveError::kNone));

  {
    base::RunLoop loop;
    webcam()->SetZoom(0x6253, base::BindLambdaForTesting([&](bool success) {
                        EXPECT_TRUE(success);
                        loop.Quit();
                      }));
    loop.Run();
  }
}

TEST_F(ViscaWebcamTest, DestroyInCommandCallbackWithQueuedCommand) {
  static constexpr uint8_t kSetZoomCmd1[] = {0x81, 0x01, 0x04, 0x47, 0x00,
                                             0x00, 0x00, 0x01, 0xFF};
  static constexpr uint8_t kSetZoomResp[] = {0x90, 0x51, 0xFF};

  SerialConnection::ReceiveEventCallback saved_receive_cb;
  EXPECT_CALL(*serial_connection(), Send(base::ToVector(kSetZoomCmd1), _))
      .WillOnce(RunOnceCallback<1>(sizeof(kSetZoomCmd1),
                                   api::serial::SendError::kNone));
  EXPECT_CALL(*serial_connection(), StartPolling(_))
      .WillOnce([&](const SerialConnection::ReceiveEventCallback& cb) {
        saved_receive_cb = cb;
      });

  int first_call_count = 0;
  bool first_success = false;
  int second_call_count = 0;
  bool second_success = true;

  webcam()->SetZoom(1, base::BindLambdaForTesting([&](bool success) {
                      ++first_call_count;
                      first_success = success;
                      ResetWebcam();
                    }));
  webcam()->SetZoom(2, base::BindLambdaForTesting([&](bool success) {
                      ++second_call_count;
                      second_success = success;
                    }));

  ASSERT_TRUE(saved_receive_cb);
  saved_receive_cb.Run(base::ToVector(kSetZoomResp),
                       api::serial::ReceiveError::kNone);

  EXPECT_EQ(1, first_call_count);
  EXPECT_TRUE(first_success);
  EXPECT_EQ(1, second_call_count);
  EXPECT_FALSE(second_success);
}

TEST_F(ViscaWebcamTest, IgnoreSpuriousReceiveEventWhileIdle) {
  static constexpr uint8_t kSetZoomCmd[] = {0x81, 0x01, 0x04, 0x47, 0x00,
                                            0x00, 0x00, 0x01, 0xFF};
  static constexpr uint8_t kSetZoomResp[] = {0x90, 0x51, 0xFF};

  SerialConnection::ReceiveEventCallback saved_receive_cb;
  EXPECT_CALL(*serial_connection(), Send(base::ToVector(kSetZoomCmd), _))
      .WillOnce(RunOnceCallback<1>(sizeof(kSetZoomCmd),
                                   api::serial::SendError::kNone));
  EXPECT_CALL(*serial_connection(), StartPolling(_))
      .WillOnce([&](const SerialConnection::ReceiveEventCallback& cb) {
        saved_receive_cb = cb;
      });

  int call_count = 0;
  webcam()->SetZoom(1, base::BindLambdaForTesting([&](bool success) {
                      ++call_count;
                      EXPECT_TRUE(success);
                    }));

  ASSERT_TRUE(saved_receive_cb);
  saved_receive_cb.Run(base::ToVector(kSetZoomResp),
                       api::serial::ReceiveError::kNone);
  EXPECT_EQ(1, call_count);

  // Out-of-band errors or bytes delivered after polling paused must be ignored.
  saved_receive_cb.Run({}, api::serial::ReceiveError::kParityError);
  saved_receive_cb.Run(base::ToVector(kSetZoomResp),
                       api::serial::ReceiveError::kNone);
  EXPECT_EQ(1, call_count);
}

TEST_F(ViscaWebcamApiTest, CloseDuringInFlightCommand) {
  const std::string webcam_id = OpenSerialWebcam();
  ASSERT_FALSE(webcam_id.empty());

  // Pause serial consumption after the first byte so the 15-byte pan command
  // remains in flight over the 1-byte send pipe when closeWebcam() runs.
  base::RunLoop pause_loop;
  fake_port_->PauseAfterNextWriteByte(pause_loop.QuitClosure());

  auto set_fn = base::MakeRefCounted<WebcamPrivateSetFunction>();
  set_fn->set_extension(extension());
  set_fn->SetArgs(base::test::ParseJsonList(
      base::StringPrintf("[\"%s\", {\"pan\": 10}]", webcam_id.c_str())));
  auto dispatcher =
      std::make_unique<ExtensionFunctionDispatcher>(browser_context());
  set_fn->SetDispatcher(dispatcher->AsWeakPtr());
  api_test_utils::SendResponseHelper set_response_helper(set_fn.get());
  set_fn->preserve_results_for_testing();
  set_fn->RunWithValidation().Execute();

  pause_loop.Run();
  ASSERT_FALSE(set_response_helper.has_response());

  auto close_fn = base::MakeRefCounted<WebcamPrivateCloseWebcamFunction>();
  RunFunction(close_fn, base::StringPrintf("[\"%s\"]", webcam_id.c_str()));

  fake_port_->set_pause_write_consumption(false);
  fake_port_->WaitForPortDisconnected();
  EXPECT_TRUE(fake_port_->port_disconnected());

  set_response_helper.WaitForResponse();
  EXPECT_TRUE(set_response_helper.has_response());
  EXPECT_FALSE(set_response_helper.GetResponse());
}

TEST_F(ViscaWebcamApiTest, OpenSetGetAndCloseReleasesConnection) {
  const std::string webcam_id = OpenSerialWebcam();
  ASSERT_FALSE(webcam_id.empty());

  auto set_fn = base::MakeRefCounted<WebcamPrivateSetFunction>();
  EXPECT_TRUE(RunFunctionAndReturnValue(
      set_fn,
      base::StringPrintf("[\"%s\", {\"zoom\": 100}]", webcam_id.c_str())));

  auto get_fn = base::MakeRefCounted<WebcamPrivateGetFunction>();
  std::optional<base::Value> get_result = RunFunctionAndReturnValue(
      get_fn, base::StringPrintf("[\"%s\"]", webcam_id.c_str()));
  ASSERT_TRUE(get_result && get_result->is_dict());
  EXPECT_EQ(0x000A, get_result->GetDict().FindDouble("pan"));
  EXPECT_EQ(0x0014, get_result->GetDict().FindDouble("tilt"));
  EXPECT_EQ(0x1234, get_result->GetDict().FindDouble("zoom"));
  EXPECT_EQ(0x0102, get_result->GetDict().FindDouble("focus"));

  auto close_fn = base::MakeRefCounted<WebcamPrivateCloseWebcamFunction>();
  RunFunction(close_fn, base::StringPrintf("[\"%s\"]", webcam_id.c_str()));

  fake_port_->WaitForPortDisconnected();
  EXPECT_TRUE(fake_port_->port_disconnected());
}

TEST_F(ViscaWebcamApiTest, FailedAndDuplicateOpen) {
  fake_port_->set_fail_address_set(true);
  {
    auto open_fn =
        base::MakeRefCounted<WebcamPrivateOpenSerialWebcamFunction>();
    EXPECT_EQ(
        "Can't open serial webcam.",
        RunFunctionAndReturnError(
            open_fn, base::StringPrintf("[\"%s\", {\"protocol\": \"visca\"}]",
                                        kFakeSerialPortPath)));
    fake_port_->WaitForPortDisconnected();
    EXPECT_TRUE(fake_port_->port_disconnected());
  }

  // Concurrent open on the same path must fail synchronously with "Path in
  // use".
  fake_port_->set_fail_address_set(false);
  base::RunLoop pause_loop;
  fake_port_->PauseAfterNextWriteByte(pause_loop.QuitClosure());

  auto first_open_fn =
      base::MakeRefCounted<WebcamPrivateOpenSerialWebcamFunction>();
  first_open_fn->set_extension(extension());
  first_open_fn->SetArgs(base::test::ParseJsonList(base::StringPrintf(
      "[\"%s\", {\"protocol\": \"visca\"}]", kFakeSerialPortPath)));
  auto dispatcher =
      std::make_unique<ExtensionFunctionDispatcher>(browser_context());
  first_open_fn->SetDispatcher(dispatcher->AsWeakPtr());
  api_test_utils::SendResponseHelper first_response_helper(first_open_fn.get());
  first_open_fn->preserve_results_for_testing();
  first_open_fn->RunWithValidation().Execute();
  pause_loop.Run();
  ASSERT_FALSE(first_response_helper.has_response());

  auto concurrent_open_fn =
      base::MakeRefCounted<WebcamPrivateOpenSerialWebcamFunction>();
  EXPECT_EQ("Path in use",
            RunFunctionAndReturnError(
                concurrent_open_fn,
                base::StringPrintf("[\"%s\", {\"protocol\": \"visca\"}]",
                                   kFakeSerialPortPath)));

  fake_port_->set_pause_write_consumption(false);
  first_response_helper.WaitForResponse();
  ASSERT_TRUE(first_response_helper.GetResponse());
}

TEST_F(ViscaWebcamApiTest, ResetPanAndZoomCompletesAndHandlesClose) {
  const std::string webcam_id = OpenSerialWebcam();
  ASSERT_FALSE(webcam_id.empty());

  {
    auto noop_reset_fn = base::MakeRefCounted<WebcamPrivateResetFunction>();
    EXPECT_TRUE(RunFunctionAndReturnValue(
        noop_reset_fn, base::StringPrintf("[\"%s\", {}]", webcam_id.c_str())));
  }
  {
    auto reset_fn = base::MakeRefCounted<WebcamPrivateResetFunction>();
    EXPECT_TRUE(RunFunctionAndReturnValue(
        reset_fn, base::StringPrintf("[\"%s\", {\"pan\": 0, \"zoom\": 0}]",
                                     webcam_id.c_str())));
  }

  base::RunLoop pause_loop;
  fake_port_->PauseAfterNextWriteByte(pause_loop.QuitClosure());
  auto in_flight_reset_fn = base::MakeRefCounted<WebcamPrivateResetFunction>();
  in_flight_reset_fn->set_extension(extension());
  in_flight_reset_fn->SetArgs(base::test::ParseJsonList(base::StringPrintf(
      "[\"%s\", {\"pan\": 0, \"zoom\": 0}]", webcam_id.c_str())));
  auto dispatcher =
      std::make_unique<ExtensionFunctionDispatcher>(browser_context());
  in_flight_reset_fn->SetDispatcher(dispatcher->AsWeakPtr());
  api_test_utils::SendResponseHelper reset_response_helper(
      in_flight_reset_fn.get());
  in_flight_reset_fn->preserve_results_for_testing();
  in_flight_reset_fn->RunWithValidation().Execute();
  pause_loop.Run();
  ASSERT_FALSE(reset_response_helper.has_response());

  auto close_fn = base::MakeRefCounted<WebcamPrivateCloseWebcamFunction>();
  RunFunction(close_fn, base::StringPrintf("[\"%s\"]", webcam_id.c_str()));

  fake_port_->set_pause_write_consumption(false);
  fake_port_->WaitForPortDisconnected();
  reset_response_helper.WaitForResponse();
  EXPECT_FALSE(reset_response_helper.GetResponse());
}

TEST_F(ViscaWebcamApiTest, DestroyApiWhileOpenInFlightReleasesWebcam) {
  auto api = std::make_unique<WebcamPrivateAPI>(browser_context());

  base::RunLoop pause_loop;
  fake_port_->PauseAfterNextWriteByte(pause_loop.QuitClosure());

  bool open_callback_called = false;
  api->OpenSerialWebcam(
      extension()->id(), kFakeSerialPortPath,
      base::BindLambdaForTesting(
          [&](const std::string&, WebcamPrivateAPI::OpenSerialWebcamResult) {
            open_callback_called = true;
          }));
  pause_loop.Run();

  api.reset();
  fake_port_->set_pause_write_consumption(false);
  fake_port_->WaitForPortDisconnected();

  EXPECT_TRUE(fake_port_->port_disconnected());
  EXPECT_FALSE(open_callback_called);
}

}  // namespace extensions
