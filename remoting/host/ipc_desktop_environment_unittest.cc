// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/ipc_desktop_environment.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/message_loop/message_pump_type.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "ipc/ipc_channel.h"
#include "ipc/ipc_channel_proxy.h"
#include "ipc/ipc_listener.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/scoped_interface_endpoint_handle.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "remoting/base/auto_thread.h"
#include "remoting/base/auto_thread_task_runner.h"
#include "remoting/base/capabilities.h"
#include "remoting/base/constants.h"
#include "remoting/base/fifo_buffer.h"
#include "remoting/host/audio_capturer.h"
#include "remoting/host/base/desktop_environment_options.h"
#include "remoting/host/desktop_environment.h"
#include "remoting/host/desktop_process.h"
#include "remoting/host/desktop_session.h"
#include "remoting/host/desktop_session_connector.h"
#include "remoting/host/desktop_session_proxy.h"
#include "remoting/host/fake_keyboard_layout_monitor.h"
#include "remoting/host/fake_mouse_cursor_monitor.h"
#include "remoting/host/host_mock_objects.h"
#include "remoting/host/host_window.h"
#include "remoting/host/mojom/desktop_session.mojom.h"
#include "remoting/proto/audio.pb.h"
#include "remoting/proto/event.pb.h"
#include "remoting/proto/url_forwarder_control.pb.h"
#include "remoting/protocol/capability_names.h"
#include "remoting/protocol/clipboard_stub.h"
#include "remoting/protocol/fake_desktop_capturer.h"
#include "remoting/protocol/protocol_mock_objects.h"
#include "remoting/protocol/test_event_matchers.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capturer.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"
#include "ui/events/types/event_type.h"

using base::test::RunCallback;
using base::test::RunOnceCallback;
using base::test::RunOnceClosure;
using testing::_;
using testing::AnyNumber;
using testing::AtLeast;
using testing::AtMost;
using testing::ByMove;
using testing::DeleteArg;
using testing::DoAll;
using testing::InSequence;
using testing::Return;
using testing::ReturnRef;

namespace remoting {

using protocol::test::EqualsTouchEvent;
using protocol::test::EqualsTouchEventTypeAndId;

using SetUpUrlForwarderResponse =
    protocol::UrlForwarderControl::SetUpUrlForwarderResponse;

namespace {

class PacketSendingAudioCapturer : public AudioCapturer {
 public:
  explicit PacketSendingAudioCapturer(base::OnceClosure on_destroyed)
      : on_destroyed_(std::move(on_destroyed)) {}
  ~PacketSendingAudioCapturer() override { std::move(on_destroyed_).Run(); }

  bool Start(const PacketCapturedCallback& callback) override {
    auto packet = std::make_unique<AudioPacket>();
    packet->set_encoding(AudioPacket::ENCODING_RAW);
    packet->set_sampling_rate(AudioPacket::SAMPLING_RATE_48000);
    packet->set_bytes_per_sample(AudioPacket::BYTES_PER_SAMPLE_2);
    packet->set_channels(AudioPacket::CHANNELS_STEREO);
    packet->add_data("test_audio_data");
    callback.Run(std::move(packet));
    return true;
  }

 private:
  base::OnceClosure on_destroyed_;
};

class MockScreenCapturerCallback : public webrtc::DesktopCapturer::Callback {
 public:
  MockScreenCapturerCallback() = default;

  MockScreenCapturerCallback(const MockScreenCapturerCallback&) = delete;
  MockScreenCapturerCallback& operator=(const MockScreenCapturerCallback&) =
      delete;

  ~MockScreenCapturerCallback() override = default;

  MOCK_METHOD(void, OnFrameCaptureStart, (), (override));
  MOCK_METHOD(void,
              OnCaptureResult,
              (webrtc::DesktopCapturer::Result,
               std::unique_ptr<webrtc::DesktopFrame>),
              (override));
};

class MockDesktopSessionManager;

// Receives messages sent from the desktop process to the daemon.
class MockDaemonListener : public IPC::Listener,
                           public mojom::DesktopSessionRequestHandler {
 public:
  MockDaemonListener() = default;

  MockDaemonListener(const MockDaemonListener&) = delete;
  MockDaemonListener& operator=(const MockDaemonListener&) = delete;

  ~MockDaemonListener() override = default;

  void OnAssociatedInterfaceRequest(
      const std::string& interface_name,
      mojo::ScopedInterfaceEndpointHandle handle) override;

  MOCK_METHOD(void,
              ConnectDesktopChannel,
              (mojo::ScopedMessagePipeHandle handle),
              (override));
  MOCK_METHOD(void, InjectSecureAttentionSequence, (), (override));
  MOCK_METHOD(void, CrashNetworkProcess, (), (override));
  MOCK_METHOD(void, OnChannelConnected, (std::int32_t), (override));
  MOCK_METHOD(void, OnChannelError, (), (override));

  void Disconnect();

 private:
  mojo::AssociatedReceiver<mojom::DesktopSessionRequestHandler>
      desktop_session_request_handler_{this};
};

void MockDaemonListener::OnAssociatedInterfaceRequest(
    const std::string& interface_name,
    mojo::ScopedInterfaceEndpointHandle handle) {
  if (interface_name == mojom::DesktopSessionRequestHandler::Name_) {
    mojo::PendingAssociatedReceiver<mojom::DesktopSessionRequestHandler>
        pending_receiver(std::move(handle));
    desktop_session_request_handler_.Bind(std::move(pending_receiver));
  }
}

void MockDaemonListener::Disconnect() {
  desktop_session_request_handler_.reset();
}

class MockDesktopSessionManager : public mojom::DesktopSessionManager {
 public:
  MockDesktopSessionManager() = default;
  ~MockDesktopSessionManager() override = default;

  // mojom::DesktopSessionManager implementation.
  MOCK_METHOD(void,
              GetDesktopSession,
              (mojo::PendingReceiver<mojom::DesktopSession>,
               mojo::PendingRemote<mojom::DesktopSessionEvents>,
               mojom::DesktopSessionOptionsPtr),
              (override));
  MOCK_METHOD(void,
              CreateDesktopSession,
              (int, mojom::DesktopSessionOptionsPtr));
  MOCK_METHOD(void,
              ReconnectDesktopSession,
              (int, mojom::DesktopSessionOptionsPtr));
  MOCK_METHOD(void, SetScreenResolution, (int, const ScreenResolution&));
};

class FakeDesktopSession : public mojom::DesktopSession {
 public:
  FakeDesktopSession(
      int terminal_id,
      MockDesktopSessionManager* session_manager,
      mojo::PendingRemote<mojom::DesktopSessionEvents> events_remote,
      base::RepeatingCallback<void()> close_callback)
      : terminal_id_(terminal_id),
        session_manager_(session_manager),
        events_remote_(std::move(events_remote)),
        close_callback_(std::move(close_callback)) {}

  void SetScreenResolution(const ScreenResolution& resolution) override {
    if (session_manager_) {
      session_manager_->SetScreenResolution(terminal_id_, resolution);
    }
  }

  void Bind(mojo::PendingReceiver<mojom::DesktopSession> receiver) {
    receiver_.reset();
    receiver_.Bind(std::move(receiver));
    receiver_.set_disconnect_handler(close_callback_);
  }

  void ResetReceiver() { receiver_.reset(); }

 private:
  int terminal_id_;
  raw_ptr<MockDesktopSessionManager> session_manager_;
  mojo::PendingRemote<mojom::DesktopSessionEvents> events_remote_;
  base::RepeatingCallback<void()> close_callback_;
  mojo::Receiver<mojom::DesktopSession> receiver_{this};
};

}  // namespace

class IpcDesktopEnvironmentTest : public testing::Test {
 public:
  IpcDesktopEnvironmentTest();
  ~IpcDesktopEnvironmentTest() override;

  void SetUp() override;
  void TearDown() override;

  void CreateDesktopSession(int terminal_id,
                            mojom::DesktopSessionOptionsPtr options);
  void ReconnectDesktopSession(int terminal_id,
                               mojom::DesktopSessionOptionsPtr options);
  void CloseDesktopSession(int terminal_id);

  // Creates a DesktopEnvironment with a fake webrtc::DesktopCapturer, to mock
  // DesktopEnvironmentFactory::Create().
  void OnCreateDesktopEnvironment(
      base::WeakPtr<ClientSessionControl>,
      base::WeakPtr<ClientSessionEvents>,
      const DesktopEnvironmentOptions&,
      DesktopEnvironmentFactory::CreateCallback callback);

  // Creates a fake InputInjector, to mock
  // DesktopEnvironment::CreateInputInjector().
  std::unique_ptr<InputInjector> CreateInputInjector();

  // Creates a new desktop environment and initializes related variables. Must
  // be called when there are no active desktop environments.
  void CreateDesktopEnvironment();

  // Deletes the desktop environment. This will also destroy the desktop
  // process and delete the DesktopEnvironmentFactory.
  void DeleteDesktopEnvironment();

  // Forwards |event| to |clipboard_stub_|.
  void ReflectClipboardEvent(const protocol::ClipboardEvent& event);

 protected:
  // Creates and starts an instance of desktop process object.
  void CreateDesktopProcess();

  // Destroys the desktop process object created by CreateDesktopProcess().
  void DestroyDesktopProcess();

  // Creates a new remote URL forwarder configurator for the desktop process.
  void ResetRemoteUrlForwarderConfigurator();

  // Invoked when ConnectDesktopChannel() is called over IPC.
  void ConnectDesktopChannel(mojo::ScopedMessagePipeHandle desktop_pipe);

  // Runs until there are no references to |task_runner_|. Calls after the main
  // loop has been run are no-op.
  void RunMainLoopUntilDone();

  // Some tests require |setup_run_loop_| to be reset so we need a method which
  // can be bound that will quit the current run loop.
  void QuitSetupRunLoop();

  // Returns the number of active desktop sessions
  size_t ActiveDesktopSessionsCount() const;

  // Returns the desktop connection for `terminal_id`, or nullptr if not found.
  const IpcDesktopEnvironmentFactory::DesktopConnection* GetConnection(
      int terminal_id) const;

  void OnDesktopSessionAgentAttached(
      int terminal_id,
      mojo::ScopedMessagePipeHandle desktop_pipe);
  void OnTerminalDisconnected(int terminal_id,
                              ErrorCode error_code,
                              const std::string& error_details,
                              const SourceLocation& error_location);

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::UI};

  // Runs until |desktop_session_proxy_| is connected to the desktop.
  std::unique_ptr<base::RunLoop> setup_run_loop_;

  scoped_refptr<AutoThreadTaskRunner> task_runner_;
  scoped_refptr<AutoThreadTaskRunner> io_task_runner_;

  std::string client_jid_;

  // Clipboard stub that receives clipboard events from the desktop process.
  raw_ptr<protocol::ClipboardStub, AcrossTasksDanglingUntriaged>
      clipboard_stub_;

  std::unique_ptr<IpcDesktopEnvironmentFactory>
  CreateDesktopEnvironmentFactory();

  // The daemons's end of the daemon-to-desktop channel.
  std::unique_ptr<IPC::ChannelProxy> desktop_channel_;
  mojo::ScopedMessagePipeHandle desktop_channel_client_pipe_;

  MockDesktopSessionManager mock_desktop_session_manager_;
  std::unique_ptr<FakeDesktopSession> fake_desktop_session_;

  // Delegate that is passed to |desktop_channel_|.
  MockDaemonListener desktop_listener_;

  std::unique_ptr<IpcDesktopEnvironmentFactory> desktop_environment_factory_;
  std::unique_ptr<DesktopEnvironment> desktop_environment_;

  // The IPC input injector.
  std::unique_ptr<InputInjector> input_injector_;

  // The IPC screen controls.
  std::unique_ptr<ScreenControls> screen_controls_;

  // The IPC screen capturer.
  std::unique_ptr<DesktopCapturer> video_capturer_;

  // Represents the desktop process running in a user session.
  std::unique_ptr<DesktopProcess> desktop_process_;

  // Input injector owned by |desktop_process_|.
  raw_ptr<MockInputInjector, AcrossTasksDanglingUntriaged>
      remote_input_injector_;

  // Clipboard stub passed by the desktop session agent to
  // `remote_input_injector_`. It holds a reference to the desktop process's
  // caller task runner, so it must be released in DestroyDesktopProcess().
  std::unique_ptr<protocol::ClipboardStub> remote_clipboard_stub_;

  base::WeakPtr<protocol::FakeDesktopCapturer> remote_desktop_capturer_;
  base::WeakPtr<ClientSessionControl> remote_client_session_control_;

  // Will be transferred to the caller of
  // MockDesktopEnvironment::CreateUrlForwarderConfigurator().
  // We create the configurator in advance to allow setting expectations before
  // the desktop process is being created, during which the configurator will be
  // used.
  std::unique_ptr<MockUrlForwarderConfigurator>
      owned_remote_url_forwarder_configurator_;
  raw_ptr<MockUrlForwarderConfigurator, AcrossTasksDanglingUntriaged>
      remote_url_forwarder_configurator_;
  std::unique_ptr<UrlForwarderConfigurator> url_forwarder_configurator_;

  // The last |terminal_id| passed to ConnectTermina();
  int terminal_id_;

  MockScreenCapturerCallback desktop_capturer_callback_;

  MockClientSessionControl client_session_control_;
  base::WeakPtrFactory<ClientSessionControl> client_session_control_factory_;

  MockClientSessionEvents client_session_events_;
  base::WeakPtrFactory<MockClientSessionEvents> client_session_events_factory_{
      &client_session_events_};
  base::OnceCallback<void(MockDesktopEnvironment*)>
      on_desktop_environment_created_;

 private:
  // Runs until there are no references to |task_runner_|.
  base::RunLoop main_run_loop_;
};

IpcDesktopEnvironmentTest::IpcDesktopEnvironmentTest()
    : client_jid_("user@domain/rest-of-jid"),
      clipboard_stub_(nullptr),
      remote_input_injector_(nullptr),
      terminal_id_(-1),
      client_session_control_factory_(&client_session_control_) {}

IpcDesktopEnvironmentTest::~IpcDesktopEnvironmentTest() = default;

void IpcDesktopEnvironmentTest::SetUp() {
  // Arrange to run |message_loop_| until no components depend on it.
  task_runner_ =
      new AutoThreadTaskRunner(task_environment_.GetMainThreadTaskRunner(),
                               main_run_loop_.QuitClosure());

  io_task_runner_ = AutoThread::CreateWithType("IPC thread", task_runner_,
                                               base::MessagePumpType::IO);

  setup_run_loop_ = std::make_unique<base::RunLoop>();

  // Set expectation that the DaemonProcess will send DesktopAttached message
  // once it is ready.
  EXPECT_CALL(desktop_listener_, OnChannelConnected(_)).Times(AnyNumber());
  EXPECT_CALL(desktop_listener_, ConnectDesktopChannel(_))
      .Times(AnyNumber())
      .WillRepeatedly([&](mojo::ScopedMessagePipeHandle desktop_pipe) {
        ConnectDesktopChannel(std::move(desktop_pipe));
      });
  EXPECT_CALL(desktop_listener_, OnChannelError())
      .Times(AnyNumber())
      .WillOnce(
          Invoke(this, &IpcDesktopEnvironmentTest::DestroyDesktopProcess));

  // Intercept requests to connect and disconnect a terminal.
  EXPECT_CALL(mock_desktop_session_manager_, CreateDesktopSession(_, _))
      .Times(AnyNumber())
      .WillRepeatedly(
          Invoke(this, &IpcDesktopEnvironmentTest::CreateDesktopSession));
  EXPECT_CALL(mock_desktop_session_manager_, ReconnectDesktopSession(_, _))
      .Times(AnyNumber())
      .WillRepeatedly(
          Invoke(this, &IpcDesktopEnvironmentTest::ReconnectDesktopSession));

  EXPECT_CALL(client_session_control_, client_jid())
      .Times(AnyNumber())
      .WillRepeatedly(ReturnRef(client_jid_));
  EXPECT_CALL(client_session_control_, DisconnectSession(_, _, _))
      .Times(AnyNumber())
      .WillRepeatedly(InvokeWithoutArgs(
          this, &IpcDesktopEnvironmentTest::DeleteDesktopEnvironment));
  EXPECT_CALL(client_session_control_, OnLocalPointerMoved(_, _)).Times(0);
  EXPECT_CALL(client_session_control_, SetDisableInputs(_)).Times(0);

  // Most tests will only call this once but reattach will call multiple times.
  EXPECT_CALL(client_session_events_, OnDesktopAttached())
      .Times(AnyNumber())
      .WillRepeatedly(InvokeWithoutArgs(
          this, &IpcDesktopEnvironmentTest::QuitSetupRunLoop));
  EXPECT_CALL(client_session_events_, OnDesktopDetached()).Times(AnyNumber());

  int next_terminal_id = 0;
  EXPECT_CALL(mock_desktop_session_manager_, GetDesktopSession(_, _, _))
      .Times(AnyNumber())
      .WillRepeatedly(
          [this, next_terminal_id](
              mojo::PendingReceiver<mojom::DesktopSession> control_receiver,
              mojo::PendingRemote<mojom::DesktopSessionEvents> events_remote,
              mojom::DesktopSessionOptionsPtr options) mutable {
            if (terminal_id_ >= 0) {
              fake_desktop_session_->Bind(std::move(control_receiver));
              ReconnectDesktopSession(terminal_id_, std::move(options));
            } else {
              int terminal_id = next_terminal_id++;
              fake_desktop_session_ = std::make_unique<FakeDesktopSession>(
                  terminal_id, &mock_desktop_session_manager_,
                  std::move(events_remote),
                  base::BindRepeating(
                      &IpcDesktopEnvironmentTest::CloseDesktopSession,
                      base::Unretained(this), terminal_id));
              fake_desktop_session_->Bind(std::move(control_receiver));
              CreateDesktopSession(terminal_id, std::move(options));
            }
          });

  // Create a desktop environment instance.
  desktop_environment_factory_ = CreateDesktopEnvironmentFactory();
  CreateDesktopEnvironment();
}

void IpcDesktopEnvironmentTest::TearDown() {
  // Tests must ensure DestroyDesktopProcess() is called and
  // `desktop_environment_factory_` is destroyed. Otherwise this will hang
  // indefinitely.
  RunMainLoopUntilDone();
}

void IpcDesktopEnvironmentTest::CreateDesktopSession(
    int terminal_id,
    mojom::DesktopSessionOptionsPtr options) {
  EXPECT_NE(terminal_id_, terminal_id);

  terminal_id_ = terminal_id;
  CreateDesktopProcess();
}

void IpcDesktopEnvironmentTest::ReconnectDesktopSession(
    int terminal_id,
    mojom::DesktopSessionOptionsPtr options) {
  EXPECT_EQ(terminal_id_, terminal_id);

  desktop_process_->ReconnectNetworkChannel();
}

void IpcDesktopEnvironmentTest::CloseDesktopSession(int terminal_id) {
  EXPECT_EQ(terminal_id_, terminal_id);

  // The IPC desktop environment is fully destroyed now. Release the remaining
  // task runners.
  desktop_environment_factory_.reset();
  DestroyDesktopProcess();
  terminal_id_ = -1;
}

void IpcDesktopEnvironmentTest::OnCreateDesktopEnvironment(
    base::WeakPtr<ClientSessionControl> client_session_control,
    base::WeakPtr<ClientSessionEvents>,
    const DesktopEnvironmentOptions&,
    DesktopEnvironmentFactory::CreateCallback callback) {
  remote_client_session_control_ = std::move(client_session_control);
  auto desktop_environment = std::make_unique<MockDesktopEnvironment>();
  auto desktop_capturer = std::make_unique<protocol::FakeDesktopCapturer>();
  remote_desktop_capturer_ = desktop_capturer->GetWeakPtr();
  EXPECT_CALL(*desktop_environment, CreateAudioCapturer()).Times(0);
  EXPECT_CALL(*desktop_environment, CreateInputInjector())
      .Times(AtMost(1))
      .WillOnce(Invoke(this, &IpcDesktopEnvironmentTest::CreateInputInjector));
  EXPECT_CALL(*desktop_environment, CreateScreenControls()).Times(AtMost(1));
  EXPECT_CALL(*desktop_environment, CreateVideoCapturer(_))
      .Times(AtMost(1))
      .WillOnce(Return(ByMove(std::move(desktop_capturer))));
  EXPECT_CALL(*desktop_environment, CreateActionExecutor()).Times(AtMost(1));
  EXPECT_CALL(*desktop_environment, CreateFileOperations()).Times(AtMost(1));
  EXPECT_CALL(*desktop_environment, CreateMouseCursorMonitor())
      .Times(AtMost(1))
      .WillOnce(Return(ByMove(std::make_unique<FakeMouseCursorMonitor>())));
  EXPECT_CALL(*desktop_environment, CreateKeyboardLayoutMonitor(_))
      .Times(AtMost(1))
      .WillOnce(Return(ByMove(std::make_unique<FakeKeyboardLayoutMonitor>())));
  EXPECT_CALL(*desktop_environment, GetCapabilities()).Times(AtMost(1));
  EXPECT_CALL(*desktop_environment, SetCapabilities(_)).Times(AtMost(1));
  DCHECK(owned_remote_url_forwarder_configurator_);
  EXPECT_CALL(*desktop_environment, CreateUrlForwarderConfigurator())
      .Times(AtMost(1))
      .WillOnce(
          Return(ByMove(std::move(owned_remote_url_forwarder_configurator_))));

  if (on_desktop_environment_created_) {
    std::move(on_desktop_environment_created_).Run(desktop_environment.get());
  }

  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(std::move(callback), std::move(desktop_environment)));
}

std::unique_ptr<InputInjector>
IpcDesktopEnvironmentTest::CreateInputInjector() {
  auto remote_input_injector =
      std::make_unique<testing::StrictMock<MockInputInjector>>();
  EXPECT_TRUE(remote_input_injector_ == nullptr);
  remote_input_injector_ = remote_input_injector.get();

  EXPECT_CALL(*remote_input_injector_, Start(_))
      .WillOnce([this](std::unique_ptr<protocol::ClipboardStub> stub) {
        remote_clipboard_stub_ = std::move(stub);
      });
  return remote_input_injector;
}

void IpcDesktopEnvironmentTest::CreateDesktopEnvironment() {
  base::test::TestFuture<std::unique_ptr<DesktopEnvironment>>
      desktop_environment_future;
  desktop_environment_factory_->Create(
      client_session_control_factory_.GetWeakPtr(),
      client_session_events_factory_.GetWeakPtr(), DesktopEnvironmentOptions(),
      desktop_environment_future.GetCallback());
  desktop_environment_ = desktop_environment_future.Take();

  screen_controls_ = desktop_environment_->CreateScreenControls();

  // Create the input injector.
  input_injector_ = desktop_environment_->CreateInputInjector();

  // Create the screen capturer.
  video_capturer_ = desktop_environment_->CreateVideoCapturer(0);

  desktop_environment_->SetCapabilities(std::string());

  url_forwarder_configurator_ =
      desktop_environment_->CreateUrlForwarderConfigurator();
  ResetRemoteUrlForwarderConfigurator();
}

void IpcDesktopEnvironmentTest::DeleteDesktopEnvironment() {
  input_injector_.reset();
  screen_controls_.reset();
  video_capturer_.reset();
  url_forwarder_configurator_.reset();

  // Trigger CloseDesktopSession().
  // `desktop_environment_` should be torn down asynchronously. Many of these
  // tests pass DeleteDesktopEnvironment() inside callbacks that are run by
  // DesktopSessionProxy, and these should not synchronously delete
  // DesktopSessionProxy.
  task_environment_.GetMainThreadTaskRunner()->DeleteSoon(
      FROM_HERE, desktop_environment_.release());
}

void IpcDesktopEnvironmentTest::ReflectClipboardEvent(
    const protocol::ClipboardEvent& event) {
  clipboard_stub_->InjectClipboardEvent(event);
}

std::unique_ptr<IpcDesktopEnvironmentFactory>
IpcDesktopEnvironmentTest::CreateDesktopEnvironmentFactory() {
  return std::make_unique<IpcDesktopEnvironmentFactory>(
      task_runner_, io_task_runner_,
      base::BindRepeating(&MockDesktopSessionManager::GetDesktopSession,
                          base::Unretained(&mock_desktop_session_manager_)));
}

void IpcDesktopEnvironmentTest::CreateDesktopProcess() {
  EXPECT_TRUE(task_runner_.get());
  EXPECT_TRUE(io_task_runner_.get());

  // Create the daemon end of the daemon-to-desktop channel.
  if (!desktop_channel_) {
    mojo::MessagePipe pipe;
    desktop_channel_ = IPC::ChannelProxy::Create(
        std::move(pipe.handle0), IPC::Channel::MODE_SERVER, &desktop_listener_,
        io_task_runner_.get(),
        base::SingleThreadTaskRunner::GetCurrentDefault());
    desktop_channel_client_pipe_ = std::move(pipe.handle1);
  }

  // Create and start the desktop process.
  desktop_process_ = std::make_unique<DesktopProcess>(
      task_runner_, io_task_runner_, io_task_runner_,
      std::move(desktop_channel_client_pipe_));

  std::unique_ptr<MockDesktopEnvironmentFactory> desktop_environment_factory(
      new MockDesktopEnvironmentFactory());
  EXPECT_CALL(*desktop_environment_factory, Create(_, _, _, _))
      .Times(AnyNumber())
      .WillRepeatedly(
          Invoke(this, &IpcDesktopEnvironmentTest::OnCreateDesktopEnvironment));
  EXPECT_CALL(*desktop_environment_factory, SupportsAudioCapture())
      .Times(AnyNumber())
      .WillRepeatedly(Return(true));

  EXPECT_TRUE(desktop_process_->Start(std::move(desktop_environment_factory)));
}

void IpcDesktopEnvironmentTest::DestroyDesktopProcess() {
  desktop_channel_.reset();
  desktop_channel_client_pipe_.reset();
  if (desktop_process_) {
    desktop_process_->OnChannelError();
    desktop_process_.reset();
  }
  desktop_listener_.Disconnect();
  remote_input_injector_ = nullptr;
  remote_clipboard_stub_.reset();
}

void IpcDesktopEnvironmentTest::ResetRemoteUrlForwarderConfigurator() {
  owned_remote_url_forwarder_configurator_ =
      std::make_unique<MockUrlForwarderConfigurator>();
  remote_url_forwarder_configurator_ =
      owned_remote_url_forwarder_configurator_.get();
  ON_CALL(*remote_url_forwarder_configurator_, IsUrlForwarderSetUp(_))
      .WillByDefault(base::test::RunOnceCallbackRepeatedly<0>(false));
}

void IpcDesktopEnvironmentTest::ConnectDesktopChannel(
    mojo::ScopedMessagePipeHandle desktop_pipe) {
  // Instruct DesktopSessionProxy to connect to the network-to-desktop pipe.
  OnDesktopSessionAgentAttached(terminal_id_, std::move(desktop_pipe));
}

void IpcDesktopEnvironmentTest::RunMainLoopUntilDone() {
  bool should_run_loop = task_runner_ != nullptr;
  task_runner_ = nullptr;
  io_task_runner_ = nullptr;
  if (should_run_loop) {
    main_run_loop_.Run();
  }
}

void IpcDesktopEnvironmentTest::QuitSetupRunLoop() {
  setup_run_loop_->Quit();
}

size_t IpcDesktopEnvironmentTest::ActiveDesktopSessionsCount() const {
  return desktop_environment_factory_
      ->active_desktop_sessions_count_for_testing();
}

const IpcDesktopEnvironmentFactory::DesktopConnection*
IpcDesktopEnvironmentTest::GetConnection(int terminal_id) const {
  return desktop_environment_factory_->GetConnectionForTesting(terminal_id);
}

void IpcDesktopEnvironmentTest::OnDesktopSessionAgentAttached(
    int terminal_id,
    mojo::ScopedMessagePipeHandle desktop_pipe) {
  desktop_environment_factory_->OnDesktopSessionAgentAttachedForTesting(
      terminal_id, std::move(desktop_pipe));
}

void IpcDesktopEnvironmentTest::OnTerminalDisconnected(
    int terminal_id,
    ErrorCode error_code,
    const std::string& error_details,
    const SourceLocation& error_location) {
  desktop_environment_factory_->OnTerminalDisconnectedForTesting(
      terminal_id, error_code, error_details, error_location);
}

// Runs until the desktop is attached and exits immediately after that.
TEST_F(IpcDesktopEnvironmentTest, BasicDesktopSession) {
  auto clipboard_stub = std::make_unique<protocol::MockClipboardStub>();
  EXPECT_CALL(*clipboard_stub, InjectClipboardEvent(_)).Times(0);

  // Start the input injector and screen capturer.
  input_injector_->Start(std::move(clipboard_stub));

  // Run the message loop until the desktop is attached.
  setup_run_loop_->Run();

  // Simulate client disconnection. Deletion of the desktop environment will
  // close the desktop session, which triggers the disconnect handler and
  // destroys `desktop_environment_factory_` and the desktop process.
  DeleteDesktopEnvironment();
}

// Check touchEvents capability is set when the desktop environment can
// inject touch events.
TEST_F(IpcDesktopEnvironmentTest, TouchEventsCapabilities) {
  // Create an environment with multi touch enabled.
  base::test::TestFuture<std::unique_ptr<DesktopEnvironment>>
      desktop_environment_future;
  desktop_environment_factory_->Create(
      client_session_control_factory_.GetWeakPtr(),
      client_session_events_factory_.GetWeakPtr(), DesktopEnvironmentOptions(),
      desktop_environment_future.GetCallback());
  desktop_environment_ = desktop_environment_future.Take();

  std::unique_ptr<protocol::MockClipboardStub> clipboard_stub(
      new protocol::MockClipboardStub());
  EXPECT_CALL(*clipboard_stub, InjectClipboardEvent(_)).Times(0);

  std::string capabilities = desktop_environment_->GetCapabilities();
  ASSERT_EQ(HasCapability(capabilities, protocol::kTouchEventsCapability),
            InputInjector::SupportsTouchEvents());

  // Start the input injector and screen capturer.
  input_injector_->Start(std::move(clipboard_stub));

  // Run the message loop until the desktop is attached.
  setup_run_loop_->Run();

  // Stop the test.
  DeleteDesktopEnvironment();
}

// Check the privacy overlay capability reflects static host support regardless
// of session policy (including curtained sessions).
TEST_F(IpcDesktopEnvironmentTest, PrivacyOverlayCapability) {
  EXPECT_EQ(HasCapability(desktop_environment_->GetCapabilities(),
                          protocol::kPrivacyOverlayCapability),
            HostWindow::IsCaptureExclusionSupported());
  {
    auto supported = HostWindow::SetCaptureExclusionSupportedForTesting(true);
    EXPECT_TRUE(HasCapability(desktop_environment_->GetCapabilities(),
                              protocol::kPrivacyOverlayCapability));
  }
  {
    auto unsupported =
        HostWindow::SetCaptureExclusionSupportedForTesting(false);
    EXPECT_FALSE(HasCapability(desktop_environment_->GetCapabilities(),
                               protocol::kPrivacyOverlayCapability));
  }

  // Advertised even for curtained sessions since it is an environment
  // capability rather than session state.
  {
    DesktopEnvironmentOptions curtained_options;
    curtained_options.set_enable_curtaining(true);
    base::test::TestFuture<std::unique_ptr<DesktopEnvironment>>
        curtained_environment_future;
    desktop_environment_factory_->Create(
        client_session_control_factory_.GetWeakPtr(),
        client_session_events_factory_.GetWeakPtr(), curtained_options,
        curtained_environment_future.GetCallback());
    std::unique_ptr<DesktopEnvironment> curtained_environment =
        curtained_environment_future.Take();
    ASSERT_TRUE(curtained_environment);

    auto supported = HostWindow::SetCaptureExclusionSupportedForTesting(true);
    EXPECT_TRUE(HasCapability(curtained_environment->GetCapabilities(),
                              protocol::kPrivacyOverlayCapability));
  }

  auto clipboard_stub = std::make_unique<protocol::MockClipboardStub>();
  EXPECT_CALL(*clipboard_stub, InjectClipboardEvent(_)).Times(0);

  // Start the input injector and screen capturer.
  input_injector_->Start(std::move(clipboard_stub));

  // Run the message loop until the desktop is attached.
  setup_run_loop_->Run();

  // Stop the test.
  DeleteDesktopEnvironment();
}

// Tests that the video capturer receives a frame over IPC.
TEST_F(IpcDesktopEnvironmentTest, CaptureFrame) {
  std::unique_ptr<protocol::MockClipboardStub> clipboard_stub(
      new protocol::MockClipboardStub());
  EXPECT_CALL(*clipboard_stub, InjectClipboardEvent(_)).Times(0);

  // Start the input injector and screen capturer.
  input_injector_->Start(std::move(clipboard_stub));

  // Run the message loop until the desktop is attached.
  setup_run_loop_->Run();

  base::test::TestFuture<void> remote_capturer_started;
  remote_desktop_capturer_->set_on_started_closure(
      remote_capturer_started.GetCallback());
  video_capturer_->Start(&desktop_capturer_callback_);

  // Wait for Start() to be called on FakeDesktopCapturer before calling
  // CaptureFrame().
  ASSERT_TRUE(remote_capturer_started.Wait());

  EXPECT_CALL(desktop_capturer_callback_, OnFrameCaptureStart());
  base::test::TestFuture<webrtc::DesktopCapturer::Result,
                         std::unique_ptr<webrtc::DesktopFrame>>
      capture_result;
  EXPECT_CALL(desktop_capturer_callback_, OnCaptureResult(_, _))
      .WillOnce(base::test::InvokeFuture(capture_result));

  // Capture a single frame.
  remote_desktop_capturer_->CaptureFrame();

  ASSERT_EQ(capture_result.Get<0>(), webrtc::DesktopCapturer::Result::SUCCESS);
  ASSERT_NE(capture_result.Get<1>(), nullptr);
  DeleteDesktopEnvironment();
}

// Tests that attaching to a new desktop works.
TEST_F(IpcDesktopEnvironmentTest, Reattach) {
  std::unique_ptr<protocol::MockClipboardStub> clipboard_stub(
      new protocol::MockClipboardStub());
  EXPECT_CALL(*clipboard_stub, InjectClipboardEvent(_)).Times(0);

  // Start the input injector and screen capturer.
  input_injector_->Start(std::move(clipboard_stub));
  video_capturer_->Start(&desktop_capturer_callback_);

  // Run the message loop until the desktop is attached.
  setup_run_loop_->Run();

  // Create and start a new desktop process object.
  setup_run_loop_ = std::make_unique<base::RunLoop>();
  DestroyDesktopProcess();
  ResetRemoteUrlForwarderConfigurator();
  CreateDesktopProcess();
  setup_run_loop_->Run();

  // Stop the test.
  DeleteDesktopEnvironment();
}



TEST_F(IpcDesktopEnvironmentTest, MultiSessionEventRouting) {
  setup_run_loop_->Run();

  mojo::ScopedMessagePipeHandle pipe_a_host, pipe_a_client;
  mojo::CreateMessagePipe(nullptr, &pipe_a_host, &pipe_a_client);

  mojo::ScopedMessagePipeHandle pipe_b_host, pipe_b_client;
  mojo::CreateMessagePipe(nullptr, &pipe_b_host, &pipe_b_client);

  OnDesktopSessionAgentAttached(0, std::move(pipe_a_client));
  OnDesktopSessionAgentAttached(1, std::move(pipe_b_client));

  DeleteDesktopEnvironment();
}

TEST_F(IpcDesktopEnvironmentTest, StartAudioInjectorCreatesSpscBuffer) {
  // Delete the default one created in SetUp() so we can set the callback.
  DeleteDesktopEnvironment();
  ASSERT_TRUE(base::test::RunUntil([this]() { return terminal_id_ == -1; }));

  // Recreate the factory.
  desktop_environment_factory_ = CreateDesktopEnvironmentFactory();

  base::test::TestFuture<MockDesktopEnvironment*> mock_env_future;
  on_desktop_environment_created_ = mock_env_future.GetCallback();

  // Recreate the environment.
  CreateDesktopEnvironment();

  // Run setup loop to attach desktop process.
  setup_run_loop_ = std::make_unique<base::RunLoop>();
  setup_run_loop_->Run();

  // Retrieve connection terminal ID and proxy pointer.
  int id = terminal_id_;
  auto* connection = GetConnection(id);
  ASSERT_NE(connection, nullptr);
  DesktopSessionProxy* proxy = connection->desktop_session_proxy;
  ASSERT_NE(proxy, nullptr);

  MockDesktopEnvironment* mock_env = mock_env_future.Get();
  ASSERT_NE(mock_env, nullptr);

  // Set expectation on MockDesktopEnvironment.
  base::test::TestFuture<std::unique_ptr<IpcFifoBufferReader>>
      received_reader_future;
  EXPECT_CALL(
      *mock_env,
      CreateAudioInjector(testing::An<std::unique_ptr<IpcFifoBufferReader>>()))
      .WillOnce([&](std::unique_ptr<IpcFifoBufferReader> reader) {
        received_reader_future.SetValue(std::move(reader));
        return nullptr;
      });

  // Create the buffer and pass to StartAudioInjector.
  std::unique_ptr<IpcFifoBufferWriter> writer;
  std::unique_ptr<IpcFifoBufferReader> reader;
  ASSERT_TRUE(CreateIpcFifoBuffer(kDefaultFifoBufferCapacity, writer, reader));

  proxy->StartAudioInjector(std::move(reader));

  // Wait for CreateAudioInjector to be called on MockDesktopEnvironment and
  // verify reader.
  std::unique_ptr<IpcFifoBufferReader> received_reader =
      received_reader_future.Take();
  ASSERT_NE(received_reader, nullptr);

  // Cleanup.
  DeleteDesktopEnvironment();
}

// Tests injection of clipboard events.
TEST_F(IpcDesktopEnvironmentTest, InjectClipboardEvent) {
  std::unique_ptr<protocol::MockClipboardStub> clipboard_stub(
      new protocol::MockClipboardStub());
  clipboard_stub_ = clipboard_stub.get();

  // Stop the test when a clipboard event is received from the desktop process.
  EXPECT_CALL(*clipboard_stub, InjectClipboardEvent(_))
      .Times(1)
      .WillOnce(InvokeWithoutArgs(
          this, &IpcDesktopEnvironmentTest::DeleteDesktopEnvironment));

  // Start the input injector and screen capturer.
  input_injector_->Start(std::move(clipboard_stub));
  video_capturer_->Start(&desktop_capturer_callback_);

  // Run the message loop until the desktop is attached.
  setup_run_loop_->Run();

  // Expect a single clipboard event.
  EXPECT_CALL(*remote_input_injector_, InjectClipboardEvent(_))
      .Times(1)
      .WillOnce(
          Invoke(this, &IpcDesktopEnvironmentTest::ReflectClipboardEvent));

  // Send a clipboard event.
  protocol::ClipboardEvent event;
  event.set_mime_type(kMimeTypeTextUtf8);
  event.set_data("a");
  input_injector_->InjectClipboardEvent(event);
}

// Tests that local clipboard events reported by the desktop's input injector on
// a different thread (e.g. `ClipboardX11` on the input thread) are forwarded to
// the network process.
TEST_F(IpcDesktopEnvironmentTest, InjectClipboardEventFromAnotherThread) {
  auto clipboard_stub = std::make_unique<protocol::MockClipboardStub>();

  // Stop the test when a clipboard event is received from the desktop process.
  EXPECT_CALL(*clipboard_stub, InjectClipboardEvent(_))
      .WillOnce(InvokeWithoutArgs(
          this, &IpcDesktopEnvironmentTest::DeleteDesktopEnvironment));

  // Start the input injector and screen capturer.
  input_injector_->Start(std::move(clipboard_stub));
  video_capturer_->Start(&desktop_capturer_callback_);

  // Run the message loop until the desktop is attached.
  setup_run_loop_->Run();
  ASSERT_TRUE(remote_clipboard_stub_);

  // Report a local clipboard event from the IO thread.
  protocol::ClipboardEvent event;
  event.set_mime_type(kMimeTypeTextUtf8);
  event.set_data("a");
  io_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&protocol::ClipboardStub::InjectClipboardEvent,
                     base::Unretained(remote_clipboard_stub_.get()), event));
}

// Tests injection of key events.
TEST_F(IpcDesktopEnvironmentTest, InjectKeyEvent) {
  std::unique_ptr<protocol::MockClipboardStub> clipboard_stub(
      new protocol::MockClipboardStub());
  EXPECT_CALL(*clipboard_stub, InjectClipboardEvent(_)).Times(0);

  // Start the input injector and screen capturer.
  input_injector_->Start(std::move(clipboard_stub));
  video_capturer_->Start(&desktop_capturer_callback_);

  // Run the message loop until the desktop is attached.
  setup_run_loop_->Run();

  // Expect a single key event.
  EXPECT_CALL(*remote_input_injector_, InjectKeyEvent(_))
      .Times(AtLeast(1))
      .WillRepeatedly(InvokeWithoutArgs(
          this, &IpcDesktopEnvironmentTest::DeleteDesktopEnvironment));

  // Send a key event.
  protocol::KeyEvent event;
  event.set_usb_keycode(0x070004);
  event.set_pressed(true);
  input_injector_->InjectKeyEvent(event);
}

// Tests injection of text events.
TEST_F(IpcDesktopEnvironmentTest, InjectTextEvent) {
  std::unique_ptr<protocol::MockClipboardStub> clipboard_stub(
      new protocol::MockClipboardStub());
  EXPECT_CALL(*clipboard_stub, InjectClipboardEvent(_)).Times(0);

  // Start the input injector and screen capturer.
  input_injector_->Start(std::move(clipboard_stub));
  video_capturer_->Start(&desktop_capturer_callback_);

  // Run the message loop until the desktop is attached.
  setup_run_loop_->Run();

  // Expect a single text event.
  EXPECT_CALL(*remote_input_injector_, InjectTextEvent(_))
      .Times(AtLeast(1))
      .WillRepeatedly(InvokeWithoutArgs(
          this, &IpcDesktopEnvironmentTest::DeleteDesktopEnvironment));

  // Send a text event.
  protocol::TextEvent event;
  event.set_text("hello");
  input_injector_->InjectTextEvent(event);
}

// Tests injection of mouse events.
TEST_F(IpcDesktopEnvironmentTest, InjectMouseEvent) {
  std::unique_ptr<protocol::MockClipboardStub> clipboard_stub(
      new protocol::MockClipboardStub());
  EXPECT_CALL(*clipboard_stub, InjectClipboardEvent(_)).Times(0);

  // Start the input injector and screen capturer.
  input_injector_->Start(std::move(clipboard_stub));
  video_capturer_->Start(&desktop_capturer_callback_);

  // Run the message loop until the desktop is attached.
  setup_run_loop_->Run();

  // Expect a single mouse event.
  EXPECT_CALL(*remote_input_injector_, InjectMouseEvent(_))
      .Times(1)
      .WillOnce(InvokeWithoutArgs(
          this, &IpcDesktopEnvironmentTest::DeleteDesktopEnvironment));

  // Send a mouse event.
  protocol::MouseEvent event;
  event.set_x(0);
  event.set_y(0);
  input_injector_->InjectMouseEvent(event);
}

// Tests injection of touch events.
TEST_F(IpcDesktopEnvironmentTest, InjectTouchEvent) {
  std::unique_ptr<protocol::MockClipboardStub> clipboard_stub(
      new protocol::MockClipboardStub());
  EXPECT_CALL(*clipboard_stub, InjectClipboardEvent(_)).Times(0);

  // Start the input injector and screen capturer.
  input_injector_->Start(std::move(clipboard_stub));
  video_capturer_->Start(&desktop_capturer_callback_);

  // Run the message loop until the desktop is attached.
  setup_run_loop_->Run();

  protocol::TouchEvent event;
  event.set_event_type(protocol::TouchEvent::TOUCH_POINT_START);
  protocol::TouchEventPoint* point = event.add_touch_points();
  point->set_id(0u);
  point->set_x(0.0f);
  point->set_y(0.0f);
  point->set_radius_x(0.0f);
  point->set_radius_y(0.0f);
  point->set_angle(0.0f);
  point->set_pressure(0.0f);

  ON_CALL(*remote_input_injector_, InjectTouchEvent(_))
      .WillByDefault(InvokeWithoutArgs(
          this, &IpcDesktopEnvironmentTest::DeleteDesktopEnvironment));

  InSequence s;
  // Expect that the event gets propagated to remote_input_injector_.
  // And one more call for ReleaseAll().
  EXPECT_CALL(*remote_input_injector_,
              InjectTouchEvent(EqualsTouchEvent(event)));
  EXPECT_CALL(*remote_input_injector_,
              InjectTouchEvent(EqualsTouchEventTypeAndId(
                  protocol::TouchEvent::TOUCH_POINT_CANCEL, 0u)));

  // Send the touch event.
  input_injector_->InjectTouchEvent(event);
}

// Tests that setting the desktop resolution works.
TEST_F(IpcDesktopEnvironmentTest, SetScreenResolution) {
  std::unique_ptr<protocol::MockClipboardStub> clipboard_stub(
      new protocol::MockClipboardStub());
  EXPECT_CALL(*clipboard_stub, InjectClipboardEvent(_)).Times(0);

  // Start the input injector and screen capturer.
  input_injector_->Start(std::move(clipboard_stub));
  video_capturer_->Start(&desktop_capturer_callback_);

  // Run the message loop until the desktop is attached.
  setup_run_loop_->Run();

  EXPECT_CALL(mock_desktop_session_manager_, SetScreenResolution(_, _))
      .Times(1)
      .WillOnce(InvokeWithoutArgs(
          this, &IpcDesktopEnvironmentTest::DeleteDesktopEnvironment));

  // Change the desktop resolution.
  screen_controls_->SetScreenResolution(
      ScreenResolution(webrtc::DesktopSize(100, 100),
                       webrtc::DesktopVector(96, 96)),
      std::nullopt);
}

TEST_F(IpcDesktopEnvironmentTest, CheckUrlForwarderState) {
  EXPECT_CALL(*remote_url_forwarder_configurator_, IsUrlForwarderSetUp(_))
      .WillOnce(RunOnceCallback<0>(true));
  base::MockCallback<UrlForwarderConfigurator::IsUrlForwarderSetUpCallback>
      callback;
  EXPECT_CALL(callback, Run(true))
      .WillOnce([&]() {
        // Do it again when the state is already known.
        url_forwarder_configurator_->IsUrlForwarderSetUp(callback.Get());
      })
      .WillOnce(InvokeWithoutArgs(
          this, &IpcDesktopEnvironmentTest::DeleteDesktopEnvironment));

  // Run the message loop until the desktop is attached.
  setup_run_loop_->Run();

  url_forwarder_configurator_->IsUrlForwarderSetUp(callback.Get());

  // Run now rather than in TearDown() so that we can verify |callback|.
  RunMainLoopUntilDone();
}

TEST_F(IpcDesktopEnvironmentTest, SetUpUrlForwarderHappyPath) {
  EXPECT_CALL(*remote_url_forwarder_configurator_, IsUrlForwarderSetUp(_))
      .WillOnce(RunOnceCallback<0>(false));
  EXPECT_CALL(*remote_url_forwarder_configurator_, SetUpUrlForwarder(_))
      .WillOnce([](auto& callback) {
        callback.Run(SetUpUrlForwarderResponse::USER_INTERVENTION_REQUIRED);
        callback.Run(SetUpUrlForwarderResponse::COMPLETE);
      });
  base::MockCallback<UrlForwarderConfigurator::SetUpUrlForwarderCallback>
      setup_state_callback;
  base::MockCallback<UrlForwarderConfigurator::IsUrlForwarderSetUpCallback>
      is_set_up_callback;

  {
    InSequence s;

    EXPECT_CALL(is_set_up_callback, Run(false)).WillOnce([&]() {
      // Post task to prevent reentrant issue.
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(&UrlForwarderConfigurator::SetUpUrlForwarder,
                         base::Unretained(url_forwarder_configurator_.get()),
                         setup_state_callback.Get()));
    });
    EXPECT_CALL(setup_state_callback,
                Run(SetUpUrlForwarderResponse::USER_INTERVENTION_REQUIRED))
        .Times(1);
    EXPECT_CALL(setup_state_callback, Run(SetUpUrlForwarderResponse::COMPLETE))
        .WillOnce([&]() {
          url_forwarder_configurator_->IsUrlForwarderSetUp(
              is_set_up_callback.Get());
        });
    EXPECT_CALL(is_set_up_callback, Run(true))
        .WillOnce(InvokeWithoutArgs(
            this, &IpcDesktopEnvironmentTest::DeleteDesktopEnvironment));
  }

  // Run the message loop until the desktop is attached.
  setup_run_loop_->Run();

  url_forwarder_configurator_->IsUrlForwarderSetUp(is_set_up_callback.Get());

  // Run now rather than in TearDown() so that we can verify |callback|.
  RunMainLoopUntilDone();
}

TEST_F(IpcDesktopEnvironmentTest, SetUpUrlForwarderFailed) {
  EXPECT_CALL(*remote_url_forwarder_configurator_, IsUrlForwarderSetUp(_))
      .WillOnce(RunOnceCallback<0>(false));
  EXPECT_CALL(*remote_url_forwarder_configurator_, SetUpUrlForwarder(_))
      .WillOnce(RunOnceCallback<0>(SetUpUrlForwarderResponse::FAILED));
  base::MockCallback<UrlForwarderConfigurator::SetUpUrlForwarderCallback>
      setup_state_callback;
  base::MockCallback<UrlForwarderConfigurator::IsUrlForwarderSetUpCallback>
      is_set_up_callback;

  {
    InSequence s;

    EXPECT_CALL(is_set_up_callback, Run(false)).WillOnce([&]() {
      // Post task to prevent reentrant issue.
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(&UrlForwarderConfigurator::SetUpUrlForwarder,
                         base::Unretained(url_forwarder_configurator_.get()),
                         setup_state_callback.Get()));
    });
    EXPECT_CALL(setup_state_callback, Run(SetUpUrlForwarderResponse::FAILED))
        .WillOnce([&]() {
          url_forwarder_configurator_->IsUrlForwarderSetUp(
              is_set_up_callback.Get());
        });
    EXPECT_CALL(is_set_up_callback, Run(false))
        .WillOnce(InvokeWithoutArgs(
            this, &IpcDesktopEnvironmentTest::DeleteDesktopEnvironment));
  }

  // Run the message loop until the desktop is attached.
  setup_run_loop_->Run();

  url_forwarder_configurator_->IsUrlForwarderSetUp(is_set_up_callback.Get());

  // Run now rather than in TearDown() so that we can verify |callback|.
  RunMainLoopUntilDone();
}

TEST_F(IpcDesktopEnvironmentTest, OnTerminalDisconnectedWithError) {
  auto clipboard_stub = std::make_unique<protocol::MockClipboardStub>();
  EXPECT_CALL(*clipboard_stub, InjectClipboardEvent(_)).Times(0);
  input_injector_->Start(std::move(clipboard_stub));

  setup_run_loop_->Run();

  EXPECT_CALL(
      client_session_control_,
      DisconnectSession(ErrorCode::SESSION_REJECTED, "Test rejection", _))
      .WillOnce(InvokeWithoutArgs(
          this, &IpcDesktopEnvironmentTest::DeleteDesktopEnvironment));

  OnTerminalDisconnected(terminal_id_, ErrorCode::SESSION_REJECTED,
                         "Test rejection", FROM_HERE);

  desktop_environment_factory_.reset();
  DestroyDesktopProcess();
}

TEST_F(IpcDesktopEnvironmentTest, OnDesktopSessionRemoteDisconnected) {
  auto clipboard_stub = std::make_unique<protocol::MockClipboardStub>();
  EXPECT_CALL(*clipboard_stub, InjectClipboardEvent(_)).Times(0);
  input_injector_->Start(std::move(clipboard_stub));

  setup_run_loop_->Run();

  base::test::TestFuture<void> disconnected_future;
  EXPECT_CALL(
      client_session_control_,
      DisconnectSession(ErrorCode::INVALID_STATE,
                        "DesktopSession control remote disconnected.", _))
      .WillOnce([this, &disconnected_future]() {
        DeleteDesktopEnvironment();
        disconnected_future.SetValue();
      });

  fake_desktop_session_->ResetReceiver();
  EXPECT_TRUE(disconnected_future.Wait());

  desktop_environment_factory_.reset();
  DestroyDesktopProcess();
}

TEST_F(IpcDesktopEnvironmentTest, AudioPacketDeliveryAndTeardownSafety) {
  auto clipboard_stub = std::make_unique<protocol::MockClipboardStub>();
  input_injector_->Start(std::move(clipboard_stub));

  base::test::TestFuture<MockDesktopEnvironment*> remote_environment;
  on_desktop_environment_created_ = remote_environment.GetCallback();
  setup_run_loop_->Run();

  int id = terminal_id_;
  auto* connection = GetConnection(id);
  ASSERT_NE(connection, nullptr);
  DesktopSessionProxy* proxy = connection->desktop_session_proxy;
  ASSERT_NE(proxy, nullptr);

  auto audio_capturer = desktop_environment_->CreateAudioCapturer();
  ASSERT_NE(audio_capturer, nullptr);

  base::test::TestFuture<void> first_capture_stopped;
  EXPECT_CALL(*remote_environment.Get(), CreateAudioCapturer()).WillOnce([&] {
    return std::make_unique<PacketSendingAudioCapturer>(
        first_capture_stopped.GetSequenceBoundCallback());
  });

  auto audio_task_runner = base::ThreadPool::CreateSingleThreadTaskRunner({});

  base::test::TestFuture<std::unique_ptr<AudioPacket>> received_packet_future;
  base::test::TestFuture<void> start_future;
  audio_task_runner->PostTask(
      FROM_HERE, base::BindOnce(
                     [](AudioCapturer* capturer,
                        AudioCapturer::PacketCapturedCallback callback,
                        base::OnceClosure done) {
                       capturer->Start(std::move(callback));
                       std::move(done).Run();
                     },
                     audio_capturer.get(),
                     received_packet_future.GetSequenceBoundRepeatingCallback(),
                     start_future.GetSequenceBoundCallback()));
  EXPECT_TRUE(start_future.Wait());

  auto received_packet = received_packet_future.Take();
  ASSERT_NE(received_packet, nullptr);
  ASSERT_EQ(received_packet->data_size(), 1);
  EXPECT_EQ(received_packet->data(0), "test_audio_data");

  // The network source stays alive while its desktop process is replaced.
  DestroyDesktopProcess();
  EXPECT_TRUE(first_capture_stopped.Wait());
  ResetRemoteUrlForwarderConfigurator();
  base::test::TestFuture<void> replacement_capture_stopped;
  on_desktop_environment_created_ = base::BindOnce(
      [](base::OnceClosure on_destroyed, MockDesktopEnvironment* environment) {
        EXPECT_CALL(*environment, CreateAudioCapturer())
            .WillOnce(
                Return(ByMove(std::make_unique<PacketSendingAudioCapturer>(
                    std::move(on_destroyed)))));
      },
      replacement_capture_stopped.GetSequenceBoundCallback());
  setup_run_loop_ = std::make_unique<base::RunLoop>();
  CreateDesktopProcess();
  setup_run_loop_->Run();
  EXPECT_EQ(received_packet_future.Take()->data(0), "test_audio_data");

  // Destroy the audio capturer on the audio sequence as WebRTC does.
  base::test::TestFuture<void> destroy_future;
  audio_task_runner->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](std::unique_ptr<AudioCapturer> capturer, base::OnceClosure done) {
            capturer.reset();
            std::move(done).Run();
          },
          std::move(audio_capturer),
          destroy_future.GetSequenceBoundCallback()));
  EXPECT_TRUE(destroy_future.Wait());
  EXPECT_TRUE(replacement_capture_stopped.Wait());

  // Stray audio packet arriving after capturer was destroyed.
  auto stray_packet = std::make_unique<AudioPacket>();
  stray_packet->add_data("stray_audio_data");
  proxy->OnAudioPacket(std::move(stray_packet));

  // With the network source gone, a new desktop must not create a capturer.
  DestroyDesktopProcess();
  ResetRemoteUrlForwarderConfigurator();
  setup_run_loop_ = std::make_unique<base::RunLoop>();
  CreateDesktopProcess();
  setup_run_loop_->Run();

  // Wait for the desktop to process a request sent after reattachment. Any
  // replayed audio request on the same control pipe will have arrived first.
  base::test::TestFuture<void> clipboard_received;
  EXPECT_CALL(*remote_input_injector_, InjectClipboardEvent(_))
      .WillOnce([&] { clipboard_received.SetValue(); });
  protocol::ClipboardEvent event;
  event.set_mime_type(kMimeTypeTextUtf8);
  event.set_data("a");
  input_injector_->InjectClipboardEvent(event);
  EXPECT_TRUE(clipboard_received.Wait());

  DeleteDesktopEnvironment();
}

#if BUILDFLAG(IS_LINUX)
TEST_F(IpcDesktopEnvironmentTest, LocalPointerButtonAndTouchEventsForwarded) {
  auto clipboard_stub = std::make_unique<protocol::MockClipboardStub>();
  input_injector_->Start(std::move(clipboard_stub));

  setup_run_loop_->Run();

  if (webrtc::DesktopCapturer::IsRunningUnderWayland()) {
    DeleteDesktopEnvironment();
    GTEST_SKIP() << "Wayland reports only kMouseMoved.";
  }

  ASSERT_TRUE(remote_client_session_control_);

  base::test::TestFuture<void> button_forwarded_future;
  EXPECT_CALL(client_session_control_,
              OnLocalPointerMoved(_, ui::EventType::kMouseMoved))
      .WillOnce([&button_forwarded_future](const webrtc::DesktopVector& pos,
                                           ui::EventType) {
        EXPECT_EQ(pos.x(), 120);
        EXPECT_EQ(pos.y(), 240);
        button_forwarded_future.SetValue();
      });
  remote_client_session_control_->OnLocalPointerMoved(
      webrtc::DesktopVector(120, 240), ui::EventType::kMousePressed);
  EXPECT_TRUE(button_forwarded_future.Wait());

  base::test::TestFuture<void> touch_forwarded_future;
  EXPECT_CALL(client_session_control_,
              OnLocalPointerMoved(_, ui::EventType::kMouseMoved))
      .WillOnce([&touch_forwarded_future](const webrtc::DesktopVector& pos,
                                          ui::EventType) {
        EXPECT_EQ(pos.x(), 300);
        EXPECT_EQ(pos.y(), 400);
        touch_forwarded_future.SetValue();
      });
  remote_client_session_control_->OnLocalPointerMoved(
      webrtc::DesktopVector(300, 400), ui::EventType::kTouchPressed);
  EXPECT_TRUE(touch_forwarded_future.Wait());

  DeleteDesktopEnvironment();
}
#endif  // BUILDFLAG(IS_LINUX)

}  // namespace remoting
