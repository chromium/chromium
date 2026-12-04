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

namespace remoting {

namespace {

class FakeCurtainMode : public CurtainMode {
 public:
  FakeCurtainMode() = default;
  ~FakeCurtainMode() override = default;

  bool Activate() override { return true; }
};

// Interaction strategy for sessions that only need curtain mode. Me2Me
// environments that show in-session UI (non-curtained sessions on macOS and
// Windows) are not created by these tests because that UI needs real windows.
class FakeInteractionStrategy : public DesktopInteractionStrategy {
 public:
  FakeInteractionStrategy() = default;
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
    ADD_FAILURE() << "In-session UI is not expected in these tests.";
    return nullptr;
  }
  std::unique_ptr<CurtainMode> CreateCurtainMode(
      base::WeakPtr<ClientSessionControl> client_session_control) override {
    return std::make_unique<FakeCurtainMode>();
  }
};

class FakeInteractionStrategyFactory
    : public DesktopInteractionStrategyFactory {
 public:
  FakeInteractionStrategyFactory() = default;
  ~FakeInteractionStrategyFactory() override = default;

  void Create(const DesktopEnvironmentOptions& options,
              CreateCallback callback) override {
    std::move(callback).Run(std::make_unique<FakeInteractionStrategy>());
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

}  // namespace remoting
