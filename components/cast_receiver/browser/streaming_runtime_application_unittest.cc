// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/cast_receiver/browser/streaming_runtime_application.h"

#include <stddef.h>

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/base64.h"
#include "base/memory/raw_ptr.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "components/cast/message_port/platform_message_port.h"
#include "components/cast/message_port/test_message_port_receiver.h"
#include "components/cast_receiver/browser/application_client.h"
#include "components/cast_receiver/browser/public/content_window_controls.h"
#include "components/cast_receiver/browser/public/embedder_application.h"
#include "components/cast_receiver/browser/public/message_port_service.h"
#include "components/cast_receiver/browser/public/streaming_config_manager.h"
#include "components/cast_receiver/browser/streaming_receiver_channel.h"
#include "components/cast_receiver/browser/test/capturing_local_frame.h"
#include "components/cast_receiver/proto/display_info.pb.h"
#include "components/cast_receiver/proto/exo_bootstrap.pb.h"
#include "components/cast_receiver/proto/input_event.pb.h"
#include "components/cast_receiver/proto/keyboard_input_service.pb.h"
#include "components/cast_streaming/common/message_serialization.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/messaging/web_message_port.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/display/test/test_screen.h"
#include "ui/events/devices/device_data_manager.h"

using testing::_;
using testing::NiceMock;
using testing::StrictMock;

namespace cast_receiver {
namespace {

class MockEmbedderApplication : public EmbedderApplication {
 public:
  MOCK_METHOD0(NotifyApplicationStarted, void());
  MOCK_METHOD2(NotifyApplicationStopped, void(ApplicationStopReason, int32_t));
  MOCK_METHOD1(NotifyMediaPlaybackChanged, void(bool));
  MOCK_METHOD1(GetAllBindings, void(GetAllBindingsCallback));
  MOCK_METHOD0(GetMessagePortService, MessagePortService*());
  MOCK_METHOD0(GetWebContents, content::WebContents*());
  MOCK_METHOD0(GetContentWindowControls, ContentWindowControls*());
  MOCK_METHOD0(GetStreamingConfigManager, StreamingConfigManager*());
};

class MockMessagePortService : public MessagePortService {
 public:
  MOCK_METHOD2(ConnectToPortAsync,
               void(std::string_view,
                    std::unique_ptr<cast_api_bindings::MessagePort>));
  MOCK_METHOD1(RegisterOutgoingPort,
               uint32_t(std::unique_ptr<cast_api_bindings::MessagePort>));
  MOCK_METHOD2(RegisterIncomingPort,
               void(uint32_t, std::unique_ptr<cast_api_bindings::MessagePort>));
  MOCK_METHOD1(Remove, void(uint32_t));
};

class MockContentWindowControls : public ContentWindowControls {
 public:
  MOCK_METHOD0(ShowWindow, void());
  MOCK_METHOD0(HideWindow, void());
  MOCK_METHOD0(EnableTouchInput, void());
  MOCK_METHOD0(DisableTouchInput, void());
};

class TestScreenWithViewOverride : public display::test::TestScreen {
 public:
  using TestScreen::TestScreen;
  display::Display GetDisplayNearestView(gfx::NativeView view) const override {
    return GetPrimaryDisplay();
  }
};

class ScopedScreenOverride {
 public:
  explicit ScopedScreenOverride(display::Screen* new_screen)
      : old_screen_(display::Screen::SetScreenInstance(nullptr)) {
    display::Screen::SetScreenInstance(new_screen);
  }
  ScopedScreenOverride(const ScopedScreenOverride&) = delete;
  ScopedScreenOverride& operator=(const ScopedScreenOverride&) = delete;
  ~ScopedScreenOverride() {
    display::Screen::SetScreenInstance(nullptr);
    if (old_screen_) {
      display::Screen::SetScreenInstance(old_screen_);
    }
  }

 private:
  raw_ptr<display::Screen> old_screen_;
};

// Verifies that `raw_message` is a serialized Exo input Cast message containing
// a single synthetic BrowserBack keyboard event with `expected_action`.
void ExpectBrowserBackCastMessage(std::string_view raw_message,
                                  KeyboardEvent::ActionType expected_action) {
  SCOPED_TRACE(testing::Message() << "expected_action=" << expected_action);
  std::string sender_id;
  std::string message_namespace;
  std::string data;
  ASSERT_TRUE(cast_streaming::DeserializeCastMessage(
      raw_message, &sender_id, &message_namespace, &data));
  EXPECT_EQ(sender_id, "test-sender");
  EXPECT_EQ(message_namespace, "urn:x-cast:com.google.cast.exo.input");

  std::string decoded_event_list;
  ASSERT_TRUE(base::Base64Decode(data, &decoded_event_list));
  InputEventList event_list;
  ASSERT_TRUE(event_list.ParseFromString(decoded_event_list));
  ASSERT_EQ(event_list.serialized_past_events_size(), 1);

  InputEvent input_event;
  ASSERT_TRUE(
      input_event.ParseFromString(event_list.serialized_past_events(0)));
  ASSERT_TRUE(input_event.has_keyboard_event());
  const KeyboardEvent& key_event = input_event.keyboard_event();
  EXPECT_EQ(key_event.action_type(), expected_action);
  EXPECT_EQ(key_event.key_code(), "BrowserBack");
  EXPECT_EQ(key_event.key_value(), "BrowserBack");
  EXPECT_EQ(input_event.timestamp_ms(), key_event.timestamp_ms());
}

}  // namespace

class StreamingRuntimeApplicationTest
    : public content::RenderViewHostTestHarness {
 protected:
  StreamingRuntimeApplicationTest()
      : app_client_(base::BindRepeating(
            []() -> network::mojom::NetworkContext* { return nullptr; })) {
    ON_CALL(embedder_app_, GetWebContents()).WillByDefault([this]() {
      return web_contents();
    });
    ON_CALL(embedder_app_, GetMessagePortService())
        .WillByDefault(testing::Return(&message_port_service_));
    ON_CALL(embedder_app_, GetContentWindowControls())
        .WillByDefault(testing::Return(&window_controls_));
    ON_CALL(embedder_app_, GetStreamingConfigManager())
        .WillByDefault(testing::Return(&config_manager_));
  }

  ~StreamingRuntimeApplicationTest() override {
    if (created_data_manager_) {
      ui::DeviceDataManager::DeleteInstance();
    }
  }

  void InitializeDeviceDataManager() {
    if (!ui::DeviceDataManager::HasInstance()) {
      ui::DeviceDataManager::CreateInstance();
      created_data_manager_ = true;
    }
  }

  struct LaunchedApp {
    std::unique_ptr<StreamingRuntimeApplication> app;
    std::unique_ptr<cast_api_bindings::MessagePort> client_port;
  };

  // Launches a StreamingRuntimeApplication with extended input enabled and
  // returns the application together with the captured cast_transport port.
  LaunchedApp LaunchAppWithExtendedInput() {
    InitializeDeviceDataManager();
    ApplicationConfig app_config;
    app_config.is_extended_input_supported = true;
    LaunchedApp result;
    result.app = std::make_unique<StreamingRuntimeApplication>(
        "test_session", std::move(app_config), app_client_);
    result.app->SetEmbedderApplication(embedder_app_);

    EXPECT_CALL(message_port_service_,
                ConnectToPortAsync("cast.__platform__.cast_transport", _))
        .WillOnce(
            [&result](std::string_view port_name,
                      std::unique_ptr<cast_api_bindings::MessagePort> port) {
              result.client_port = std::move(port);
            });

    base::MockCallback<RuntimeApplication::StatusCallback> callback;
    EXPECT_CALL(callback, Run(_));
    static_cast<RuntimeApplication&>(*result.app).Launch(callback.Get());
    return result;
  }

  // Sends a START_BOOTSTRAP Exo message over `client_port`.
  static void SendStartBootstrap(cast_api_bindings::MessagePort& client_port) {
    ExoBootstrapMessage request;
    request.set_session_id(42);
    request.mutable_bootstrap_action()->set_action(
        BootstrapAction::START_BOOTSTRAP);
    std::string serialized_request;
    ASSERT_TRUE(request.SerializeToString(&serialized_request));

    std::string cast_msg = cast_streaming::SerializeCastMessage(
        "test-sender", "urn:x-cast:com.google.cast.exo.bootstrap",
        base::Base64Encode(serialized_request));
    ASSERT_TRUE(client_port.PostMessage(cast_msg));
  }

  ApplicationClient app_client_;
  NiceMock<MockEmbedderApplication> embedder_app_;
  NiceMock<MockMessagePortService> message_port_service_;
  NiceMock<MockContentWindowControls> window_controls_;
  StreamingConfigManager config_manager_;
  bool created_data_manager_ = false;
};

TEST_F(StreamingRuntimeApplicationTest, LaunchWithoutExtendedInput) {
  ApplicationConfig app_config;
  app_config.is_extended_input_supported = false;

  StreamingRuntimeApplication app("test_session", std::move(app_config),
                                  app_client_);
  app.SetEmbedderApplication(embedder_app_);

  // We expect only Cast Transport to be connected.
  EXPECT_CALL(message_port_service_, ConnectToPortAsync(_, _)).Times(0);
  EXPECT_CALL(message_port_service_,
              ConnectToPortAsync("cast.__platform__.cast_transport", _))
      .Times(1);

  base::MockCallback<RuntimeApplication::StatusCallback> callback;
  EXPECT_CALL(callback, Run(_));
  static_cast<RuntimeApplication&>(app).Launch(callback.Get());

  // Without extended input, committing the streaming page should not transfer a
  // back-press MessagePort.
  std::unique_ptr<content::NavigationSimulator> navigation =
      content::NavigationSimulator::CreateFromPending(
          web_contents()->GetController());
  ASSERT_TRUE(navigation);
  navigation->ReadyToCommit();
  CapturingLocalFrame fake_local_frame(navigation->GetFinalRenderFrameHost());
  navigation->Commit();

  fake_local_frame.Flush();
  EXPECT_EQ(fake_local_frame.post_message_count(), 0);
}

TEST_F(StreamingRuntimeApplicationTest, LaunchWithExtendedInput) {
  InitializeDeviceDataManager();

  ApplicationConfig app_config;
  app_config.is_extended_input_supported = true;

  StreamingRuntimeApplication app("test_session", std::move(app_config),
                                  app_client_);
  app.SetEmbedderApplication(embedder_app_);

  // With port multiplexing, only cast_transport is connected.
  EXPECT_CALL(message_port_service_, ConnectToPortAsync(_, _)).Times(0);
  EXPECT_CALL(message_port_service_,
              ConnectToPortAsync("cast.__platform__.cast_transport", _))
      .Times(1);

  base::MockCallback<RuntimeApplication::StatusCallback> callback;
  EXPECT_CALL(callback, Run(_));
  static_cast<RuntimeApplication&>(app).Launch(callback.Get());

  std::string nav_url = web_contents()->GetVisibleURL().spec();
  EXPECT_THAT(nav_url, testing::HasSubstr("touch-action:none"));
  EXPECT_THAT(nav_url, testing::HasSubstr("user-scalable=no"));
  EXPECT_THAT(nav_url, testing::HasSubstr("object-fit:contain"));
  EXPECT_THAT(nav_url, testing::Not(testing::HasSubstr("object-fit:fill")));
  EXPECT_THAT(nav_url, testing::HasSubstr("'init-back-port'"));
  EXPECT_THAT(nav_url, testing::HasSubstr("'BrowserBack'"));
}

TEST_F(StreamingRuntimeApplicationTest, LaunchWithExtendedInputNoDataManager) {
  // Do NOT call InitializeDeviceDataManager() here.

  ApplicationConfig app_config;
  app_config.is_extended_input_supported = true;

  StreamingRuntimeApplication app("test_session", std::move(app_config),
                                  app_client_);
  app.SetEmbedderApplication(embedder_app_);

  // With port multiplexing, only cast_transport is connected.
  EXPECT_CALL(message_port_service_, ConnectToPortAsync(_, _)).Times(0);
  EXPECT_CALL(message_port_service_,
              ConnectToPortAsync("cast.__platform__.cast_transport", _))
      .Times(1);

  base::MockCallback<RuntimeApplication::StatusCallback> callback;
  EXPECT_CALL(callback, Run(_));
  static_cast<RuntimeApplication&>(app).Launch(callback.Get());
}

TEST_F(StreamingRuntimeApplicationTest,
       LaunchWithExtendedInputPopulatesPhysicalDisplayInfo) {
  display::Display custom_display(1);
  custom_display.set_bounds(gfx::Rect(0, 0, 1280, 800));
  custom_display.set_device_scale_factor(2.0f);
  custom_display.set_size_in_pixels(gfx::Size(2560, 1600));
  custom_display.set_rotation(display::Display::ROTATE_90);

  TestScreenWithViewOverride test_screen(/*create_display=*/true,
                                         /*register_screen=*/false);
  ScopedScreenOverride screen_override(&test_screen);
  test_screen.display_list().UpdateDisplay(custom_display);

  cast_api_bindings::TestMessagePortReceiver client_receiver;
  LaunchedApp launched = LaunchAppWithExtendedInput();
  ASSERT_TRUE(launched.client_port);
  launched.client_port->SetReceiver(&client_receiver);

  ASSERT_NO_FATAL_FAILURE(SendStartBootstrap(*launched.client_port));

  ASSERT_TRUE(client_receiver.RunUntilMessageCountEqual(1));
  std::string sender_id;
  std::string message_namespace;
  std::string data;
  ASSERT_TRUE(cast_streaming::DeserializeCastMessage(
      client_receiver.buffer()[0].first, &sender_id, &message_namespace,
      &data));

  std::string decoded_response;
  ASSERT_TRUE(base::Base64Decode(data, &decoded_response));
  ExoBootstrapMessage response;
  ASSERT_TRUE(response.ParseFromString(decoded_response));

  const DisplayInfo& display_info =
      response.bootstrap_action().launch_info().display_info();
  EXPECT_EQ(display_info.width_px(), 2560);
  EXPECT_EQ(display_info.height_px(), 1600);
  EXPECT_EQ(display_info.dpi(), 320);
  EXPECT_EQ(display_info.orientation(), DisplayInfo::DEGREES_90);
}

TEST_F(StreamingRuntimeApplicationTest,
       DisplayMetricsChangedSendsDisplayInfoOverExoDisplayChannel) {
  InitializeDeviceDataManager();

  display::Display custom_display(1);
  custom_display.set_bounds(gfx::Rect(0, 0, 1280, 800));
  custom_display.set_device_scale_factor(2.0f);
  custom_display.set_size_in_pixels(gfx::Size(2560, 1600));
  custom_display.set_rotation(display::Display::ROTATE_0);

  TestScreenWithViewOverride test_screen(/*create_display=*/true,
                                         /*register_screen=*/false);
  ScopedScreenOverride screen_override(&test_screen);
  test_screen.display_list().UpdateDisplay(custom_display);

  ApplicationConfig app_config;
  app_config.is_extended_input_supported = true;

  StreamingRuntimeApplication app("test_session", std::move(app_config),
                                  app_client_);
  app.SetEmbedderApplication(embedder_app_);

  std::unique_ptr<cast_api_bindings::MessagePort> client_port;
  EXPECT_CALL(message_port_service_,
              ConnectToPortAsync("cast.__platform__.cast_transport", _))
      .WillOnce(
          [&client_port](std::string_view port_name,
                         std::unique_ptr<cast_api_bindings::MessagePort> port) {
            client_port = std::move(port);
          });

  base::MockCallback<RuntimeApplication::StatusCallback> callback;
  EXPECT_CALL(callback, Run(_));
  static_cast<RuntimeApplication&>(app).Launch(callback.Get());

  ASSERT_TRUE(client_port);
  cast_api_bindings::TestMessagePortReceiver client_receiver;
  client_port->SetReceiver(&client_receiver);

  // Simulate a display change before START_BOOTSTRAP; the updated DisplayInfo
  // should be cached and returned in the bootstrap response.
  display::Display pre_bootstrap_display = custom_display;
  pre_bootstrap_display.set_bounds(gfx::Rect(0, 0, 960, 540));
  pre_bootstrap_display.set_size_in_pixels(gfx::Size(1920, 1080));
  test_screen.display_list().UpdateDisplay(pre_bootstrap_display);

  ExoBootstrapMessage request;
  request.set_session_id(42);
  request.mutable_bootstrap_action()->set_action(
      BootstrapAction::START_BOOTSTRAP);
  std::string serialized_request;
  ASSERT_TRUE(request.SerializeToString(&serialized_request));

  std::string cast_msg = cast_streaming::SerializeCastMessage(
      "test-sender", "urn:x-cast:com.google.cast.exo.bootstrap",
      base::Base64Encode(serialized_request));
  EXPECT_TRUE(client_port->PostMessage(cast_msg));

  // Wait for bootstrap response and completion callback.
  ASSERT_TRUE(client_receiver.RunUntilMessageCountEqual(1));
  std::string bootstrap_sender_id;
  std::string bootstrap_ns;
  std::string bootstrap_data;
  ASSERT_TRUE(cast_streaming::DeserializeCastMessage(
      client_receiver.buffer()[0].first, &bootstrap_sender_id, &bootstrap_ns,
      &bootstrap_data));
  std::string decoded_bootstrap;
  ASSERT_TRUE(base::Base64Decode(bootstrap_data, &decoded_bootstrap));
  ExoBootstrapMessage bootstrap_response;
  ASSERT_TRUE(bootstrap_response.ParseFromString(decoded_bootstrap));
  EXPECT_EQ(bootstrap_response.bootstrap_action()
                .launch_info()
                .display_info()
                .width_px(),
            1920);
  EXPECT_EQ(bootstrap_response.bootstrap_action()
                .launch_info()
                .display_info()
                .height_px(),
            1080);

  task_environment()->RunUntilIdle();
  const size_t expected_message_count = client_receiver.buffer().size() + 1;

  // Simulate display rotation to 90 degrees (1600x2560).
  display::Display rotated_display = custom_display;
  rotated_display.set_bounds(gfx::Rect(0, 0, 800, 1280));
  rotated_display.set_size_in_pixels(gfx::Size(1600, 2560));
  rotated_display.set_rotation(display::Display::ROTATE_90);
  test_screen.display_list().UpdateDisplay(rotated_display);

  ASSERT_TRUE(
      client_receiver.RunUntilMessageCountEqual(expected_message_count));
  std::string sender_id;
  std::string message_namespace;
  std::string data;
  ASSERT_TRUE(cast_streaming::DeserializeCastMessage(
      client_receiver.buffer().back().first, &sender_id, &message_namespace,
      &data));

  EXPECT_EQ(sender_id, "test-sender");
  EXPECT_EQ(message_namespace, "urn:x-cast:com.google.cast.exo.display");

  std::string decoded_info;
  ASSERT_TRUE(base::Base64Decode(data, &decoded_info));
  DisplayInfo received_info;
  ASSERT_TRUE(received_info.ParseFromString(decoded_info));

  EXPECT_EQ(received_info.width_px(), 1600);
  EXPECT_EQ(received_info.height_px(), 2560);
  EXPECT_EQ(received_info.dpi(), 320);
  EXPECT_EQ(received_info.orientation(), DisplayInfo::DEGREES_90);

  // Changing bounds origin fires DISPLAY_METRIC_BOUNDS without changing
  // DisplayInfo; deduplication should suppress sending a duplicate message.
  rotated_display.set_bounds(gfx::Rect(10, 0, 800, 1280));
  test_screen.display_list().UpdateDisplay(rotated_display);
  task_environment()->RunUntilIdle();
  EXPECT_EQ(client_receiver.buffer().size(), expected_message_count);
}

TEST_F(StreamingRuntimeApplicationTest,
       BrowserBackMessagePortForwardsKeyDownAndKeyUpOverExoInputChannel) {
  cast_api_bindings::TestMessagePortReceiver client_receiver;
  LaunchedApp launched = LaunchAppWithExtendedInput();
  ASSERT_TRUE(launched.client_port);

  // Commit the pending data:text/html navigation. Before bootstrap completes,
  // no back-press MessagePort should be transferred.
  std::unique_ptr<content::NavigationSimulator> navigation =
      content::NavigationSimulator::CreateFromPending(
          web_contents()->GetController());
  ASSERT_TRUE(navigation);
  navigation->ReadyToCommit();
  CapturingLocalFrame fake_local_frame(navigation->GetFinalRenderFrameHost());
  navigation->Commit();

  fake_local_frame.Flush();
  EXPECT_EQ(fake_local_frame.post_message_count(), 0);

  // Complete Exo bootstrap to bind the back-press MessagePort.
  launched.client_port->SetReceiver(&client_receiver);
  ASSERT_NO_FATAL_FAILURE(SendStartBootstrap(*launched.client_port));
  ASSERT_TRUE(client_receiver.RunUntilMessageCountEqual(1));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_local_frame.post_message_count() == 1; }));
  EXPECT_EQ(fake_local_frame.last_message(), u"init-back-port");
  ASSERT_TRUE(fake_local_frame.transferred_port().IsValid());

  // Posting "BrowserBack" from the page should forward KEY_DOWN then KEY_UP
  // over the Exo input channel.
  const size_t initial_message_count = client_receiver.buffer().size();
  ASSERT_TRUE(fake_local_frame.transferred_port().PostMessage(
      blink::WebMessagePort::Message(u"BrowserBack")));
  ASSERT_TRUE(
      client_receiver.RunUntilMessageCountEqual(initial_message_count + 2));
  ExpectBrowserBackCastMessage(
      client_receiver.buffer()[initial_message_count].first,
      KeyboardEvent::KEY_DOWN);
  ExpectBrowserBackCastMessage(
      client_receiver.buffer()[initial_message_count + 1].first,
      KeyboardEvent::KEY_UP);

  // Stopping the application tears down StreamingInputObserver and disconnects
  // the back-press MessagePort.
  base::MockCallback<RuntimeApplication::StatusCallback> stop_callback;
  EXPECT_CALL(stop_callback, Run(_));
  static_cast<RuntimeApplication&>(*launched.app).Stop(stop_callback.Get());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return fake_local_frame.transferred_port().is_errored(); }));
}

}  // namespace cast_receiver
