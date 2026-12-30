// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/me2me_desktop_environment.h"

#include <memory>
#include <utility>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "remoting/base/capabilities.h"
#include "remoting/host/action_executor.h"
#include "remoting/host/active_display_monitor.h"
#include "remoting/host/audio_capturer.h"
#include "remoting/host/base/desktop_environment_options.h"
#include "remoting/host/client_session_control.h"
#include "remoting/host/curtain_mode.h"
#include "remoting/host/desktop_display_info_monitor.h"
#include "remoting/host/desktop_environment.h"
#include "remoting/host/desktop_interaction_strategy.h"
#include "remoting/host/desktop_resizer.h"
#include "remoting/host/host_window.h"
#include "remoting/host/input_injector.h"
#include "remoting/host/input_monitor/local_input_monitor.h"
#include "remoting/host/keyboard_layout_monitor.h"
#include "remoting/protocol/capability_names.h"
#include "remoting/protocol/desktop_capturer.h"
#include "remoting/protocol/mouse_cursor_monitor.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
#include <string>
#include <vector>

#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "remoting/host/host_mock_objects.h"
#include "testing/gmock/include/gmock/gmock.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)

namespace remoting {

namespace {

class FakeCurtainMode : public CurtainMode {
 public:
  FakeCurtainMode() = default;
  ~FakeCurtainMode() override = default;

  bool Activate() override { return true; }
};

class FakeLocalInputMonitor : public LocalInputMonitor {
 public:
  FakeLocalInputMonitor() = default;
  ~FakeLocalInputMonitor() override = default;

  void StartMonitoringForClientSession(
      base::WeakPtr<ClientSessionControl> client_session_control) override {}
  void StartMonitoring(PointerMoveCallback on_pointer_input,
                       KeyPressedCallback on_keyboard_input,
                       base::RepeatingClosure on_error) override {}
};

// Interaction strategy that supports curtain mode and local input monitoring
// only. The test fails if a local input monitor is created when
// `expect_in_session_ui` is false.
class FakeInteractionStrategy : public DesktopInteractionStrategy {
 public:
  explicit FakeInteractionStrategy(bool expect_in_session_ui)
      : expect_in_session_ui_(expect_in_session_ui) {}
  ~FakeInteractionStrategy() override = default;

  std::unique_ptr<ActionExecutor> CreateActionExecutor() override {
    return nullptr;
  }
  std::unique_ptr<AudioCapturer> CreateAudioCapturer() override {
    return nullptr;
  }
  std::unique_ptr<InputInjector> CreateInputInjector() override {
    return nullptr;
  }
  std::unique_ptr<DesktopResizer> CreateDesktopResizer() override {
    return nullptr;
  }
  std::unique_ptr<DesktopCapturer> CreateVideoCapturer(
      webrtc::ScreenId id) override {
    return nullptr;
  }
  std::unique_ptr<protocol::MouseCursorMonitor> CreateMouseCursorMonitor()
      override {
    return nullptr;
  }
  std::unique_ptr<KeyboardLayoutMonitor> CreateKeyboardLayoutMonitor(
      base::RepeatingCallback<void(const protocol::KeyboardLayout&)> callback)
      override {
    return nullptr;
  }
  std::unique_ptr<ActiveDisplayMonitor> CreateActiveDisplayMonitor(
      base::RepeatingCallback<void(webrtc::ScreenId)> callback) override {
    return nullptr;
  }
  std::unique_ptr<DesktopDisplayInfoMonitor> CreateDisplayInfoMonitor()
      override {
    return nullptr;
  }
  std::unique_ptr<LocalInputMonitor> CreateLocalInputMonitor() override {
    EXPECT_TRUE(expect_in_session_ui_)
        << "In-session UI is not expected in this test.";
    return std::make_unique<FakeLocalInputMonitor>();
  }
  std::unique_ptr<CurtainMode> CreateCurtainMode(
      base::WeakPtr<ClientSessionControl> client_session_control) override {
    return std::make_unique<FakeCurtainMode>();
  }

 private:
  const bool expect_in_session_ui_;
};

class FakeInteractionStrategyFactory
    : public DesktopInteractionStrategyFactory {
 public:
  FakeInteractionStrategyFactory() = default;
  ~FakeInteractionStrategyFactory() override = default;

  void Create(const DesktopEnvironmentOptions& options,
              CreateCallback callback) override {
    std::move(callback).Run(std::make_unique<FakeInteractionStrategy>(
        /*expect_in_session_ui=*/false));
  }
};

class Me2MeDesktopEnvironmentTest : public testing::Test {
 protected:
  std::unique_ptr<DesktopEnvironment> CreateDesktopEnvironment(
      bool enable_curtaining) {
    DesktopEnvironmentOptions options;
    options.set_enable_curtaining(enable_curtaining);
    options.set_enable_privacy_overlay(true);
    base::test::TestFuture<std::unique_ptr<DesktopEnvironment>> future;
    factory_.Create(base::WeakPtr<ClientSessionControl>(),
                    /*client_session_events=*/nullptr, options,
                    future.GetCallback());
    return future.Take();
  }

  base::test::TaskEnvironment task_environment_;
  Me2MeDesktopEnvironmentFactory factory_{
      task_environment_.GetMainThreadTaskRunner(),
      task_environment_.GetMainThreadTaskRunner(),
      std::make_unique<FakeInteractionStrategyFactory>()};
};

}  // namespace

TEST_F(Me2MeDesktopEnvironmentTest,
       AdvertisesPrivacyOverlayCapabilityBasedOnEnvironmentSupport) {
  std::unique_ptr<DesktopEnvironment> desktop_environment =
      CreateDesktopEnvironment(/*enable_curtaining=*/true);
  ASSERT_TRUE(desktop_environment);

  {
    auto supported = HostWindow::SetCaptureExclusionSupportedForTesting(true);
    EXPECT_TRUE(HasCapability(desktop_environment->GetCapabilities(),
                              protocol::kPrivacyOverlayCapability));
  }
  {
    auto unsupported =
        HostWindow::SetCaptureExclusionSupportedForTesting(false);
    EXPECT_FALSE(HasCapability(desktop_environment->GetCapabilities(),
                               protocol::kPrivacyOverlayCapability));
  }
}

#if BUILDFLAG(IS_LINUX)
// Linux Me2Me hosts show no in-session UI, so a non-curtained environment can
// be created here. The capability check itself is shared by all platforms.
TEST_F(Me2MeDesktopEnvironmentTest,
       NonCurtainedSessionAdvertisesPrivacyOverlayOnlyWhenSupported) {
  std::unique_ptr<DesktopEnvironment> desktop_environment =
      CreateDesktopEnvironment(/*enable_curtaining=*/false);
  ASSERT_TRUE(desktop_environment);

  EXPECT_FALSE(HasCapability(desktop_environment->GetCapabilities(),
                             protocol::kPrivacyOverlayCapability));
  {
    auto supported = HostWindow::SetCaptureExclusionSupportedForTesting(true);
    EXPECT_TRUE(HasCapability(desktop_environment->GetCapabilities(),
                              protocol::kPrivacyOverlayCapability));
  }
  {
    auto unsupported =
        HostWindow::SetCaptureExclusionSupportedForTesting(false);
    EXPECT_FALSE(HasCapability(desktop_environment->GetCapabilities(),
                               protocol::kPrivacyOverlayCapability));
  }
}
#endif  // BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)

namespace {

enum class InSessionWindow { kPrivacyOverlay, kDisconnectWindow };

class FakeHostWindow : public HostWindow {
 public:
  FakeHostWindow() = default;
  ~FakeHostWindow() override = default;

  void Start(const base::WeakPtr<ClientSessionControl>& client_session_control)
      override {}
};

// Me2Me environment that records which in-session windows it was asked to
// create instead of creating real ones.
class TestMe2MeDesktopEnvironment : public Me2MeDesktopEnvironment {
 public:
  TestMe2MeDesktopEnvironment(
      scoped_refptr<base::SingleThreadTaskRunner> task_runner,
      base::WeakPtr<ClientSessionControl> client_session_control,
      const DesktopEnvironmentOptions& options,
      bool expect_in_session_ui)
      : Me2MeDesktopEnvironment(
            task_runner,
            task_runner,
            std::make_unique<FakeInteractionStrategy>(expect_in_session_ui),
            client_session_control,
            options) {}
  ~TestMe2MeDesktopEnvironment() override = default;

  using Me2MeDesktopEnvironment::InitializeSecurity;

  const std::vector<InSessionWindow>& created_windows() const {
    return created_windows_;
  }

 protected:
  std::unique_ptr<HostWindow> CreatePrivacyOverlay(
      std::unique_ptr<LocalInputMonitor> local_input_monitor) override {
    EXPECT_TRUE(local_input_monitor);
    created_windows_.push_back(InSessionWindow::kPrivacyOverlay);
    return std::make_unique<FakeHostWindow>();
  }
  std::unique_ptr<HostWindow> CreateAutoHidingDisconnectWindow(
      std::unique_ptr<LocalInputMonitor> local_input_monitor) override {
    EXPECT_TRUE(local_input_monitor);
    created_windows_.push_back(InSessionWindow::kDisconnectWindow);
    return std::make_unique<FakeHostWindow>();
  }

 private:
  std::vector<InSessionWindow> created_windows_;
};

struct InSessionWindowTestCase {
  std::string name;
  bool enable_curtaining = false;
  bool enable_privacy_overlay = false;
  bool capture_exclusion_supported = false;
  std::vector<InSessionWindow> expected_windows;
};

class Me2MeDesktopEnvironmentWindowTest
    : public testing::TestWithParam<InSessionWindowTestCase> {
 protected:
  Me2MeDesktopEnvironmentWindowTest() {
    ON_CALL(client_session_control_, client_jid())
        .WillByDefault(testing::ReturnRef(client_jid_));
  }

  base::test::TaskEnvironment task_environment_;
  const std::string client_jid_ = "user@domain/rest-of-jid";
  testing::NiceMock<MockClientSessionControl> client_session_control_;
  base::WeakPtrFactory<ClientSessionControl> client_session_control_factory_{
      &client_session_control_};
};

}  // namespace

TEST_P(Me2MeDesktopEnvironmentWindowTest, CreatesExpectedWindow) {
  auto capture_exclusion = HostWindow::SetCaptureExclusionSupportedForTesting(
      GetParam().capture_exclusion_supported);
  DesktopEnvironmentOptions options;
  options.set_enable_curtaining(GetParam().enable_curtaining);
  options.set_enable_privacy_overlay(GetParam().enable_privacy_overlay);
  auto desktop_environment = std::make_unique<TestMe2MeDesktopEnvironment>(
      task_environment_.GetMainThreadTaskRunner(),
      client_session_control_factory_.GetWeakPtr(), options,
      /*expect_in_session_ui=*/!GetParam().expected_windows.empty());

  EXPECT_TRUE(desktop_environment->InitializeSecurity(
      client_session_control_factory_.GetWeakPtr()));
  EXPECT_EQ(desktop_environment->created_windows(),
            GetParam().expected_windows);

  // `HostWindowProxy` starts and destroys its window in posted tasks.
  desktop_environment.reset();
  base::RunLoop run_loop;
  task_environment_.GetMainThreadTaskRunner()->PostTask(FROM_HERE,
                                                        run_loop.QuitClosure());
  run_loop.Run();
}

INSTANTIATE_TEST_SUITE_P(
    All,
    Me2MeDesktopEnvironmentWindowTest,
    testing::Values(
        InSessionWindowTestCase{
            .name = "OverlayWhenRequestedAndSupported",
            .enable_privacy_overlay = true,
            .capture_exclusion_supported = true,
            .expected_windows = {InSessionWindow::kPrivacyOverlay}},
        InSessionWindowTestCase{
            .name = "DisconnectWindowWhenOverlayUnsupported",
            .enable_privacy_overlay = true,
            .expected_windows = {InSessionWindow::kDisconnectWindow}},
        InSessionWindowTestCase{
            .name = "DisconnectWindowWhenOverlayNotRequested",
            .capture_exclusion_supported = true,
            .expected_windows = {InSessionWindow::kDisconnectWindow}},
        InSessionWindowTestCase{.name = "NoWindowWhenCurtained",
                                .enable_curtaining = true,
                                .enable_privacy_overlay = true,
                                .capture_exclusion_supported = true}),
    [](const testing::TestParamInfo<InSessionWindowTestCase>& info) {
      return info.param.name;
    });

#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)

}  // namespace remoting
