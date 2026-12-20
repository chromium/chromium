// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/idle/idle.h"

#include <dbus/dbus-shared.h>

#include <string>
#include <utility>

#include "base/callback_list.h"
#include "base/functional/callback_helpers.h"
#include "base/nix/xdg_util.h"
#include "base/test/repeating_test_future.h"
#include "base/test/task_environment.h"
#include "components/dbus/thread_linux/dbus_thread_linux.h"
#include "components/dbus/utils/read_value.h"
#include "components/dbus/utils/variant.h"
#include "components/dbus/utils/write_value.h"
#include "components/dbus/xdg/portal.h"
#include "components/dbus/xdg/portal_constants.h"
#include "components/dbus/xdg/request.h"
#include "dbus/message.h"
#include "dbus/mock_bus.h"
#include "dbus/mock_object_proxy.h"
#include "dbus/object_path.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/idle/idle_internal.h"
#include "ui/base/idle/scoped_set_idle_state.h"

namespace ui {

namespace {

using ::testing::_;
using ::testing::HasSubstr;
using ::testing::Property;
using ::testing::Return;

constexpr char kInhibitInterfaceName[] = "org.freedesktop.portal.Inhibit";
constexpr char kRequestInterfaceName[] = "org.freedesktop.portal.Request";
constexpr char kFdoScreenSaverService[] = "org.freedesktop.ScreenSaver";
constexpr char kFdoScreenSaverPath[] = "/org/freedesktop/ScreenSaver";

class IdleLinuxDBusTest : public testing::Test {
 public:
  void SetUp() override {
    dbus_xdg::SetPortalStateForTesting(
        dbus_xdg::PortalRegistrarState::kSuccess);
    bus_ = base::MakeRefCounted<dbus::MockBus>(dbus::Bus::Options());
    dbus_proxy_ = base::MakeRefCounted<dbus::MockObjectProxy>(
        bus_.get(), DBUS_SERVICE_DBUS, dbus::ObjectPath(DBUS_PATH_DBUS));
    portal_proxy_ = base::MakeRefCounted<dbus::MockObjectProxy>(
        bus_.get(), dbus_xdg::kPortalServiceName,
        dbus::ObjectPath(dbus_xdg::kPortalObjectPath));
    request_proxy_ = base::MakeRefCounted<dbus::MockObjectProxy>(
        bus_.get(), dbus_xdg::kPortalServiceName,
        dbus::ObjectPath("/org/freedesktop/portal/desktop/request/1"));
    session_proxy_ = base::MakeRefCounted<dbus::MockObjectProxy>(
        bus_.get(), dbus_xdg::kPortalServiceName,
        dbus::ObjectPath("/org/freedesktop/portal/desktop/session/1"));
    screensaver_proxy_ = base::MakeRefCounted<dbus::MockObjectProxy>(
        bus_.get(), kFdoScreenSaverService,
        dbus::ObjectPath(kFdoScreenSaverPath));

    EXPECT_CALL(*bus_, GetConnectionName()).WillRepeatedly(Return("test"));
    EXPECT_CALL(*bus_, GetObjectProxy(DBUS_SERVICE_DBUS,
                                      dbus::ObjectPath(DBUS_PATH_DBUS)))
        .WillRepeatedly(Return(dbus_proxy_.get()));
    EXPECT_CALL(*bus_,
                GetObjectProxy(dbus_xdg::kPortalServiceName,
                               dbus::ObjectPath(dbus_xdg::kPortalObjectPath)))
        .WillRepeatedly(Return(portal_proxy_.get()));
    EXPECT_CALL(*bus_, GetObjectProxy(dbus_xdg::kPortalServiceName,
                                      Property(&dbus::ObjectPath::value,
                                               HasSubstr("/request/"))))
        .WillRepeatedly(Return(request_proxy_.get()));
    EXPECT_CALL(*bus_, GetObjectProxy(dbus_xdg::kPortalServiceName,
                                      Property(&dbus::ObjectPath::value,
                                               HasSubstr("/session/"))))
        .WillRepeatedly(Return(session_proxy_.get()));
    EXPECT_CALL(*bus_, GetObjectProxy(kFdoScreenSaverService,
                                      dbus::ObjectPath(kFdoScreenSaverPath)))
        .WillRepeatedly(Return(screensaver_proxy_.get()));

    SetScreenSaverWatcherBusForTesting(bus_);
  }

  void TearDown() override {
    SetScreenSaverWatcherBusForTesting(nullptr);
    dbus_xdg::SetPortalStateForTesting(dbus_xdg::PortalRegistrarState::kIdle);
  }

 protected:
  void SetUpInhibitPortal() {
    EXPECT_CALL(*session_proxy_, CallMethodWithErrorResponse(_, _, _))
        .WillRepeatedly(Return());
    EXPECT_CALL(*portal_proxy_,
                ConnectToSignal(kInhibitInterfaceName, "StateChanged", _, _))
        .WillOnce(
            [this](const std::string& interface_name,
                   const std::string& signal_name,
                   dbus::ObjectProxy::SignalCallback signal_callback,
                   dbus::ObjectProxy::OnConnectedCallback connected_callback) {
              state_changed_callback_ = std::move(signal_callback);
              std::move(connected_callback)
                  .Run(interface_name, signal_name, true);
            });

    EXPECT_CALL(*request_proxy_,
                ConnectToSignal(kRequestInterfaceName, "Response", _, _))
        .WillOnce(
            [this](const std::string& interface_name,
                   const std::string& signal_name,
                   dbus::ObjectProxy::SignalCallback signal_callback,
                   dbus::ObjectProxy::OnConnectedCallback connected_callback) {
              response_signal_callback_ = std::move(signal_callback);
              std::move(connected_callback)
                  .Run(interface_name, signal_name, true);
            });

    EXPECT_CALL(*portal_proxy_, CallMethodWithErrorResponse(_, _, _))
        .WillOnce([this](dbus::MethodCall* call, int timeout_ms,
                         dbus::ObjectProxy::ResponseOrErrorCallback cb) {
          ASSERT_EQ(call->GetInterface(), kInhibitInterfaceName);
          ASSERT_EQ(call->GetMember(), "CreateMonitor");
          dbus::MessageReader reader(call);
          std::string window;
          ASSERT_TRUE(reader.PopString(&window));
          auto options = dbus_utils::ReadValue<dbus_xdg::Dictionary>(reader);
          ASSERT_TRUE(options);
          auto session_token = std::move(options->at("session_handle_token"))
                                   .Take<std::string>();
          auto handle_token =
              std::move(options->at("handle_token")).Take<std::string>();
          ASSERT_TRUE(session_token);
          ASSERT_TRUE(handle_token);
          session_path_ = dbus::ObjectPath(
              base::nix::XdgDesktopPortalSessionPath("test", *session_token));

          auto response = dbus::Response::CreateEmpty();
          dbus::MessageWriter writer(response.get());
          writer.AppendObjectPath(dbus::ObjectPath(
              base::nix::XdgDesktopPortalRequestPath("test", *handle_token)));
          std::move(cb).Run(response.get(), nullptr);

          dbus::Signal response_signal(kRequestInterfaceName, "Response");
          dbus::MessageWriter signal_writer(&response_signal);
          signal_writer.AppendUint32(0);
          dbus_xdg::Dictionary results;
          results["session_handle"] =
              dbus_utils::Variant::Wrap<"s">(session_path_.value());
          dbus_utils::WriteValue(signal_writer, results);
          response_signal_callback_.Run(&response_signal);
        });
  }

  void SetUpDirectFdoScreenSaver(bool initial_active) {
    EXPECT_CALL(*dbus_proxy_, CallMethod(_, _, _))
        .WillOnce([](dbus::MethodCall* call, int timeout_ms,
                     dbus::ObjectProxy::ResponseCallback cb) {
          ASSERT_EQ(call->GetMember(), "NameHasOwner");
          dbus::MessageReader reader(call);
          std::string name;
          ASSERT_TRUE(reader.PopString(&name));
          EXPECT_EQ(name, kFdoScreenSaverService);
          auto response = dbus::Response::CreateEmpty();
          dbus::MessageWriter writer(response.get());
          writer.AppendBool(true);
          std::move(cb).Run(response.get());
        });

    EXPECT_CALL(*screensaver_proxy_,
                ConnectToSignal(kFdoScreenSaverService, "ActiveChanged", _, _))
        .WillOnce(
            [this](const std::string& interface_name,
                   const std::string& signal_name,
                   dbus::ObjectProxy::SignalCallback signal_callback,
                   dbus::ObjectProxy::OnConnectedCallback connected_callback) {
              active_changed_callback_ = std::move(signal_callback);
              std::move(connected_callback)
                  .Run(interface_name, signal_name, true);
            });

    EXPECT_CALL(*screensaver_proxy_, CallMethodWithErrorResponse(_, _, _))
        .WillOnce(
            [initial_active](dbus::MethodCall* call, int timeout_ms,
                             dbus::ObjectProxy::ResponseOrErrorCallback cb) {
              ASSERT_EQ(call->GetMember(), "GetActive");
              auto response = dbus::Response::CreateEmpty();
              dbus::MessageWriter writer(response.get());
              writer.AppendBool(initial_active);
              std::move(cb).Run(response.get(), nullptr);
            });
  }

  void EmitPortalScreensaverActive(bool active) {
    ASSERT_TRUE(state_changed_callback_);
    ASSERT_TRUE(session_path_.IsValid());
    dbus::Signal signal(kInhibitInterfaceName, "StateChanged");
    dbus::MessageWriter writer(&signal);
    writer.AppendObjectPath(session_path_);
    dbus_xdg::Dictionary dict;
    dict["screensaver-active"] = dbus_utils::Variant::Wrap<"b">(active);
    dict["session-state"] = dbus_utils::Variant::Wrap<"u">(1u);
    dbus_utils::WriteValue(writer, dict);
    state_changed_callback_.Run(&signal);
  }

  base::test::TaskEnvironment task_environment_;
  scoped_refptr<dbus::MockBus> bus_;
  scoped_refptr<dbus::MockObjectProxy> dbus_proxy_;
  scoped_refptr<dbus::MockObjectProxy> portal_proxy_;
  scoped_refptr<dbus::MockObjectProxy> request_proxy_;
  scoped_refptr<dbus::MockObjectProxy> session_proxy_;
  scoped_refptr<dbus::MockObjectProxy> screensaver_proxy_;
  dbus::ObjectProxy::SignalCallback response_signal_callback_;
  dbus::ObjectProxy::SignalCallback state_changed_callback_;
  dbus::ObjectProxy::SignalCallback active_changed_callback_;
  dbus::ObjectPath session_path_;
};

}  // namespace

// When the idle state is overridden for testing, registering a screen lock
// callback must not create the shared D-Bus thread and buses, so that tests
// never probe the host's session bus for a ScreenSaver service.
TEST(IdleLinuxTest, AddScreenLockCallbackWithOverrideDoesNotUseDBus) {
  base::test::TaskEnvironment task_environment;
  ASSERT_FALSE(dbus_thread_linux::IsInitializedForTesting())
      << "Another test leaked the shared D-Bus thread.";
  ScopedSetIdleState scoped_idle_state(IDLE_STATE_ACTIVE);

  base::CallbackListSubscription subscription =
      AddScreenLockCallback(base::DoNothing());

  EXPECT_FALSE(dbus_thread_linux::IsInitializedForTesting());

  // If this regresses, shut the D-Bus thread down while the task environment
  // is still alive so that it doesn't leak into later tests.
  if (dbus_thread_linux::IsInitializedForTesting()) {
    dbus_thread_linux::Shutdown();
  }
}

TEST_F(IdleLinuxDBusTest, SandboxedUsesInhibitPortal) {
  base::nix::ScopedAppSandboxOverrideForTesting sandbox(
      base::nix::AppSandbox::kFlatpak);
  SetUpInhibitPortal();
  EXPECT_CALL(*dbus_proxy_, CallMethod(_, _, _)).Times(0);

  base::test::RepeatingTestFuture<bool> notifications;
  base::CallbackListSubscription subscription =
      AddScreenLockCallback(notifications.GetCallback());

  EmitPortalScreensaverActive(false);
  EXPECT_FALSE(notifications.Take());
  EXPECT_FALSE(CheckIdleStateIsLocked());

  EmitPortalScreensaverActive(true);
  EXPECT_TRUE(notifications.Take());
  EXPECT_TRUE(CheckIdleStateIsLocked());

  // Duplicate values must not re-notify.
  EmitPortalScreensaverActive(true);
  EXPECT_TRUE(CheckIdleStateIsLocked());
  EXPECT_TRUE(notifications.IsEmpty());

  EmitPortalScreensaverActive(false);
  EXPECT_FALSE(notifications.Take());
  EXPECT_FALSE(CheckIdleStateIsLocked());
  EXPECT_TRUE(notifications.IsEmpty());
}

TEST_F(IdleLinuxDBusTest, SandboxedFallsBackToDirectServiceWhenPortalFails) {
  base::nix::ScopedAppSandboxOverrideForTesting sandbox(
      base::nix::AppSandbox::kFlatpak);
  dbus_xdg::SetPortalStateForTesting(dbus_xdg::PortalRegistrarState::kFailed);
  SetUpDirectFdoScreenSaver(/*initial_active=*/true);

  base::test::RepeatingTestFuture<bool> notifications;
  base::CallbackListSubscription subscription =
      AddScreenLockCallback(notifications.GetCallback());

  EXPECT_TRUE(notifications.Take());
  EXPECT_TRUE(CheckIdleStateIsLocked());
  EXPECT_TRUE(notifications.IsEmpty());
}

TEST_F(IdleLinuxDBusTest, UnsandboxedUsesDirectService) {
  base::nix::ScopedAppSandboxOverrideForTesting sandbox(
      base::nix::AppSandbox::kNone);
  EXPECT_CALL(*portal_proxy_, ConnectToSignal(_, _, _, _)).Times(0);
  SetUpDirectFdoScreenSaver(/*initial_active=*/false);

  base::test::RepeatingTestFuture<bool> notifications;
  base::CallbackListSubscription subscription =
      AddScreenLockCallback(notifications.GetCallback());

  EXPECT_FALSE(CheckIdleStateIsLocked());

  ASSERT_TRUE(active_changed_callback_);
  dbus::Signal active_signal(kFdoScreenSaverService, "ActiveChanged");
  dbus::MessageWriter writer(&active_signal);
  writer.AppendBool(true);
  active_changed_callback_.Run(&active_signal);

  EXPECT_TRUE(notifications.Take());
  EXPECT_TRUE(CheckIdleStateIsLocked());
  EXPECT_TRUE(notifications.IsEmpty());
}

}  // namespace ui
