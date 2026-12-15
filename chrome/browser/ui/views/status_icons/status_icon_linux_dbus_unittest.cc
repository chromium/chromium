// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/status_icons/status_icon_linux_dbus.h"

#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "content/public/test/browser_task_environment.h"
#include "dbus/bus.h"
#include "dbus/dbus-shared.h"
#include "dbus/message.h"
#include "dbus/mock_bus.h"
#include "dbus/mock_exported_object.h"
#include "dbus/mock_object_proxy.h"
#include "dbus/object_path.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/linux/status_icon_linux.h"
#include "ui/menus/simple_menu_model.h"

using testing::_;

namespace {

class TestDelegate : public ui::StatusIconLinux::Delegate {
 public:
  void OnClick() override {}
  bool HasClickAction() override { return has_click_action_; }
  const gfx::ImageSkia& GetImage() const override { return image_; }
  const gfx::VectorIcon* GetIcon() const override { return icon_; }
  const std::u16string& GetToolTip() const override { return tool_tip_; }
  ui::MenuModel* GetMenuModel() const override { return menu_model_; }
  void OnImplInitializationFailed() override { failed_count_++; }
  void OnImplInitializationDelayed() override { delayed_count_++; }
  void OnImplInitialized() override { initialized_count_++; }

  int failed_count() const { return failed_count_; }
  int delayed_count() const { return delayed_count_; }
  int initialized_count() const { return initialized_count_; }

  void set_menu_model(ui::MenuModel* menu_model) { menu_model_ = menu_model; }
  void set_has_click_action(bool has_click_action) {
    has_click_action_ = has_click_action;
  }
  void set_icon(const gfx::VectorIcon* icon) { icon_ = icon; }

 private:
  bool has_click_action_ = false;
  int failed_count_ = 0;
  int delayed_count_ = 0;
  int initialized_count_ = 0;
  gfx::ImageSkia image_;
  std::u16string tool_tip_;
  raw_ptr<ui::MenuModel> menu_model_ = nullptr;
  raw_ptr<const gfx::VectorIcon> icon_ = nullptr;
};

void OnBusProxyCall(bool watcher_has_owner,
                    dbus::MethodCall* method_call,
                    int timeout_ms,
                    dbus::ObjectProxy::ResponseOrErrorCallback callback) {
  if (method_call->GetSerial() == 0) {
    method_call->SetSerial(1);
  }
  auto response = dbus::Response::FromMethodCall(method_call);
  dbus::MessageWriter writer(response.get());
  if (method_call->GetMember() == "NameHasOwner") {
    writer.AppendBool(watcher_has_owner);
  }
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(
                     [](dbus::ObjectProxy::ResponseOrErrorCallback callback,
                        std::unique_ptr<dbus::Response> response) {
                       std::move(callback).Run(response.get(), nullptr);
                     },
                     std::move(callback), std::move(response)));
}

void OnWatcherProxyCall(std::string* registered_service_out,
                        bool host_registered,
                        dbus::MethodCall* method_call,
                        int timeout_ms,
                        dbus::ObjectProxy::ResponseOrErrorCallback callback) {
  if (method_call->GetSerial() == 0) {
    method_call->SetSerial(1);
  }
  auto response = dbus::Response::FromMethodCall(method_call);
  dbus::MessageWriter writer(response.get());
  if (method_call->GetMember() == "Get") {
    dbus::MessageWriter variant_writer(nullptr);
    writer.OpenVariant("b", &variant_writer);
    variant_writer.AppendBool(host_registered);
    writer.CloseContainer(&variant_writer);
  } else if (method_call->GetMember() == "RegisterStatusNotifierItem") {
    if (registered_service_out) {
      dbus::MessageReader reader(method_call);
      reader.PopString(registered_service_out);
    }
  }
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(
                     [](dbus::ObjectProxy::ResponseOrErrorCallback callback,
                        std::unique_ptr<dbus::Response> response) {
                       std::move(callback).Run(response.get(), nullptr);
                     },
                     std::move(callback), std::move(response)));
}

}  // namespace

class StatusIconLinuxDbusTest : public testing::Test {
 public:
  StatusIconLinuxDbusTest() = default;
  ~StatusIconLinuxDbusTest() override = default;

  void SetUp() override {
    bus_ = base::MakeRefCounted<dbus::MockBus>(dbus::Bus::Options());
    bus_proxy_ = base::MakeRefCounted<dbus::MockObjectProxy>(
        bus_.get(), DBUS_SERVICE_DBUS, dbus::ObjectPath(DBUS_PATH_DBUS));
    watcher_proxy_ = base::MakeRefCounted<dbus::MockObjectProxy>(
        bus_.get(), "org.kde.StatusNotifierWatcher",
        dbus::ObjectPath("/StatusNotifierWatcher"));
    exported_item_object_ = base::MakeRefCounted<dbus::MockExportedObject>(
        bus_.get(), dbus::ObjectPath("/StatusNotifierItem"));
    exported_menu_object_ = base::MakeRefCounted<dbus::MockExportedObject>(
        bus_.get(), dbus::ObjectPath("/org/chromium/DbusMenu"));

    EXPECT_CALL(*bus_, GetDBusTaskRunner())
        .WillRepeatedly(testing::Return(
            base::SingleThreadTaskRunner::GetCurrentDefault().get()));

    EXPECT_CALL(*bus_, ShutdownAndBlock()).WillRepeatedly(testing::Return());

    EXPECT_CALL(*bus_, GetObjectProxy(_, _))
        .WillRepeatedly([this](std::string_view service_name,
                               const dbus::ObjectPath& object_path) {
          if (service_name == "org.kde.StatusNotifierWatcher") {
            return watcher_proxy_.get();
          }
          return bus_proxy_.get();
        });

    EXPECT_CALL(*bus_, GetExportedObject(_))
        .WillRepeatedly([this](const dbus::ObjectPath& object_path) {
          if (object_path.value().starts_with("/org/chromium/DbusMenu")) {
            return exported_menu_object_.get();
          }
          return exported_item_object_.get();
        });

    EXPECT_CALL(*exported_menu_object_, ExportMethod(_, _, _, _))
        .WillRepeatedly(
            [](const std::string& interface_name,
               const std::string& method_name,
               dbus::ExportedObject::MethodCallCallback callback,
               dbus::ExportedObject::OnExportedCallback on_exported_callback) {
              std::move(on_exported_callback)
                  .Run(interface_name, method_name, true);
            });

    EXPECT_CALL(*bus_, GetConnectionName())
        .WillRepeatedly(testing::Return(":1.100"));

    EXPECT_CALL(*bus_proxy_, CallMethodWithErrorResponse(_, _, _))
        .WillRepeatedly(
            [](dbus::MethodCall* method_call, int timeout_ms,
               dbus::ObjectProxy::ResponseOrErrorCallback callback) {
              OnBusProxyCall(true, method_call, timeout_ms,
                             std::move(callback));
            });

    EXPECT_CALL(*watcher_proxy_, CallMethodWithErrorResponse(_, _, _))
        .WillRepeatedly(
            [](dbus::MethodCall* method_call, int timeout_ms,
               dbus::ObjectProxy::ResponseOrErrorCallback callback) {
              OnWatcherProxyCall(nullptr, true, method_call, timeout_ms,
                                 std::move(callback));
            });

    EXPECT_CALL(*watcher_proxy_, SetNameOwnerChangedCallback(_))
        .WillRepeatedly(testing::SaveArg<0>(&name_owner_changed_callback_));
    EXPECT_CALL(*watcher_proxy_,
                ConnectToSignal("org.kde.StatusNotifierWatcher",
                                "StatusNotifierHostRegistered", _, _))
        .WillRepeatedly(testing::SaveArg<2>(&host_registered_callback_));
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  scoped_refptr<dbus::MockBus> bus_;
  scoped_refptr<dbus::MockObjectProxy> bus_proxy_;
  scoped_refptr<dbus::MockObjectProxy> watcher_proxy_;
  scoped_refptr<dbus::MockExportedObject> exported_item_object_;
  scoped_refptr<dbus::MockExportedObject> exported_menu_object_;
  dbus::ObjectProxy::NameOwnerChangedCallback name_owner_changed_callback_;
  dbus::ObjectProxy::SignalCallback host_registered_callback_;
};

TEST_F(StatusIconLinuxDbusTest, InterfaceSupport) {
  std::map<std::pair<std::string, std::string>,
           dbus::ExportedObject::MethodCallCallback>
      callbacks;

  EXPECT_CALL(*exported_item_object_, ExportMethod(_, _, _, _))
      .WillRepeatedly(
          [&](const std::string& interface_name, const std::string& method_name,
              dbus::ExportedObject::MethodCallCallback callback,
              dbus::ExportedObject::OnExportedCallback on_exported_callback) {
            callbacks[{interface_name, method_name}] = callback;
            std::move(on_exported_callback)
                .Run(interface_name, method_name, true);
          });

  TestDelegate delegate;
  auto status_icon = base::MakeRefCounted<StatusIconLinuxDbus>(bus_);
  status_icon->SetDelegate(&delegate);

  task_environment_.RunUntilIdle();

  // Check that methods are exported for both org.kde and org.freedesktop.
  EXPECT_TRUE(callbacks.contains({"org.kde.StatusNotifierItem", "Activate"}));
  EXPECT_TRUE(
      callbacks.contains({"org.freedesktop.StatusNotifierItem", "Activate"}));
  EXPECT_TRUE(
      callbacks.contains({"org.kde.StatusNotifierItem", "ContextMenu"}));
  EXPECT_TRUE(callbacks.contains(
      {"org.freedesktop.StatusNotifierItem", "ContextMenu"}));
  EXPECT_TRUE(callbacks.contains({"org.kde.StatusNotifierItem", "Scroll"}));
  EXPECT_TRUE(
      callbacks.contains({"org.freedesktop.StatusNotifierItem", "Scroll"}));
  EXPECT_TRUE(
      callbacks.contains({"org.kde.StatusNotifierItem", "SecondaryActivate"}));
  EXPECT_TRUE(callbacks.contains(
      {"org.freedesktop.StatusNotifierItem", "SecondaryActivate"}));
  EXPECT_TRUE(callbacks.contains({"org.freedesktop.DBus.Properties", "Get"}));
  EXPECT_TRUE(
      callbacks.contains({"org.freedesktop.DBus.Properties", "GetAll"}));
}

TEST_F(StatusIconLinuxDbusTest, PropertiesGetAll) {
  std::map<std::pair<std::string, std::string>,
           dbus::ExportedObject::MethodCallCallback>
      callbacks;

  EXPECT_CALL(*exported_item_object_, ExportMethod(_, _, _, _))
      .WillRepeatedly(
          [&](const std::string& interface_name, const std::string& method_name,
              dbus::ExportedObject::MethodCallCallback callback,
              dbus::ExportedObject::OnExportedCallback on_exported_callback) {
            callbacks[{interface_name, method_name}] = callback;
            std::move(on_exported_callback)
                .Run(interface_name, method_name, true);
          });

  TestDelegate delegate;
  auto status_icon = base::MakeRefCounted<StatusIconLinuxDbus>(bus_);
  status_icon->SetDelegate(&delegate);

  task_environment_.RunUntilIdle();

  auto get_all_callback =
      callbacks[{"org.freedesktop.DBus.Properties", "GetAll"}];
  ASSERT_TRUE(get_all_callback);

  // Test GetAll with org.kde.StatusNotifierItem
  {
    dbus::MethodCall method_call("org.freedesktop.DBus.Properties", "GetAll");
    method_call.SetSerial(1);
    dbus::MessageWriter writer(&method_call);
    writer.AppendString("org.kde.StatusNotifierItem");

    base::test::TestFuture<std::unique_ptr<dbus::Response>> future;
    get_all_callback.Run(&method_call, future.GetCallback());
    EXPECT_NE(future.Take(), nullptr);
  }

  // Test GetAll with org.freedesktop.StatusNotifierItem
  {
    dbus::MethodCall method_call("org.freedesktop.DBus.Properties", "GetAll");
    method_call.SetSerial(2);
    dbus::MessageWriter writer(&method_call);
    writer.AppendString("org.freedesktop.StatusNotifierItem");

    base::test::TestFuture<std::unique_ptr<dbus::Response>> future;
    get_all_callback.Run(&method_call, future.GetCallback());
    EXPECT_NE(future.Take(), nullptr);
  }

  // Test GetAll with empty interface string
  {
    dbus::MethodCall method_call("org.freedesktop.DBus.Properties", "GetAll");
    method_call.SetSerial(3);
    dbus::MessageWriter writer(&method_call);
    writer.AppendString("");

    base::test::TestFuture<std::unique_ptr<dbus::Response>> future;
    get_all_callback.Run(&method_call, future.GetCallback());
    EXPECT_NE(future.Take(), nullptr);
  }

  // Test GetAll with invalid interface
  {
    dbus::MethodCall method_call("org.freedesktop.DBus.Properties", "GetAll");
    method_call.SetSerial(4);
    dbus::MessageWriter writer(&method_call);
    writer.AppendString("org.invalid.Interface");

    base::test::TestFuture<std::unique_ptr<dbus::Response>> future;
    get_all_callback.Run(&method_call, future.GetCallback());
    EXPECT_EQ(future.Take(), nullptr);
  }
}

TEST_F(StatusIconLinuxDbusTest, RegisterStatusNotifierItem) {
  std::string registered_service;

  EXPECT_CALL(*exported_item_object_, ExportMethod(_, _, _, _))
      .WillRepeatedly(
          [](const std::string& interface_name, const std::string& method_name,
             dbus::ExportedObject::MethodCallCallback callback,
             dbus::ExportedObject::OnExportedCallback on_exported_callback) {
            std::move(on_exported_callback)
                .Run(interface_name, method_name, true);
          });

  EXPECT_CALL(*watcher_proxy_, CallMethodWithErrorResponse(_, _, _))
      .WillRepeatedly([&](dbus::MethodCall* method_call, int timeout_ms,
                          dbus::ObjectProxy::ResponseOrErrorCallback callback) {
        OnWatcherProxyCall(&registered_service, true, method_call, timeout_ms,
                           std::move(callback));
      });

  TestDelegate delegate;
  auto status_icon = base::MakeRefCounted<StatusIconLinuxDbus>(bus_);
  status_icon->SetDelegate(&delegate);

  task_environment_.RunUntilIdle();

  // The service string passed to RegisterStatusNotifierItem should be
  // the unique bus connection name.
  EXPECT_EQ(registered_service, ":1.100");
  EXPECT_EQ(delegate.delayed_count(), 0);
  EXPECT_EQ(delegate.initialized_count(), 1);
  EXPECT_EQ(delegate.failed_count(), 0);
}

TEST_F(StatusIconLinuxDbusTest, MultipleStatusIcons) {
  auto bus2 = base::MakeRefCounted<dbus::MockBus>(dbus::Bus::Options());
  auto bus_proxy2 = base::MakeRefCounted<dbus::MockObjectProxy>(
      bus2.get(), DBUS_SERVICE_DBUS, dbus::ObjectPath(DBUS_PATH_DBUS));
  auto watcher_proxy2 = base::MakeRefCounted<dbus::MockObjectProxy>(
      bus2.get(), "org.kde.StatusNotifierWatcher",
      dbus::ObjectPath("/StatusNotifierWatcher"));
  auto exported_item_object2 = base::MakeRefCounted<dbus::MockExportedObject>(
      bus2.get(), dbus::ObjectPath("/StatusNotifierItem"));
  auto exported_menu_object2 = base::MakeRefCounted<dbus::MockExportedObject>(
      bus2.get(), dbus::ObjectPath("/org/chromium/DbusMenu"));

  EXPECT_CALL(*bus2, GetConnectionName())
      .WillRepeatedly(testing::Return(":1.101"));
  EXPECT_CALL(*bus2, GetDBusTaskRunner())
      .WillRepeatedly(testing::Return(
          base::SingleThreadTaskRunner::GetCurrentDefault().get()));
  EXPECT_CALL(*bus2, ShutdownAndBlock()).WillRepeatedly(testing::Return());
  EXPECT_CALL(*bus2, GetObjectProxy(_, _))
      .WillRepeatedly([&](std::string_view service_name,
                          const dbus::ObjectPath& object_path) {
        if (service_name == "org.kde.StatusNotifierWatcher") {
          return watcher_proxy2.get();
        }
        return bus_proxy2.get();
      });
  EXPECT_CALL(*bus2, GetExportedObject(_))
      .WillRepeatedly([&](const dbus::ObjectPath& object_path) {
        if (object_path.value().starts_with("/org/chromium/DbusMenu")) {
          return exported_menu_object2.get();
        }
        return exported_item_object2.get();
      });
  EXPECT_CALL(*exported_menu_object2, ExportMethod(_, _, _, _))
      .WillRepeatedly(
          [](const std::string& interface_name, const std::string& method_name,
             dbus::ExportedObject::MethodCallCallback callback,
             dbus::ExportedObject::OnExportedCallback on_exported_callback) {
            std::move(on_exported_callback)
                .Run(interface_name, method_name, true);
          });
  EXPECT_CALL(*bus_proxy2, CallMethodWithErrorResponse(_, _, _))
      .WillRepeatedly([](dbus::MethodCall* method_call, int timeout_ms,
                         dbus::ObjectProxy::ResponseOrErrorCallback callback) {
        OnBusProxyCall(true, method_call, timeout_ms, std::move(callback));
      });

  std::string registered_service1;
  std::string registered_service2;

  EXPECT_CALL(*exported_item_object_, ExportMethod(_, _, _, _))
      .WillRepeatedly(
          [](const std::string& interface_name, const std::string& method_name,
             dbus::ExportedObject::MethodCallCallback callback,
             dbus::ExportedObject::OnExportedCallback on_exported_callback) {
            std::move(on_exported_callback)
                .Run(interface_name, method_name, true);
          });
  EXPECT_CALL(*exported_item_object2, ExportMethod(_, _, _, _))
      .WillRepeatedly(
          [](const std::string& interface_name, const std::string& method_name,
             dbus::ExportedObject::MethodCallCallback callback,
             dbus::ExportedObject::OnExportedCallback on_exported_callback) {
            std::move(on_exported_callback)
                .Run(interface_name, method_name, true);
          });

  EXPECT_CALL(*watcher_proxy_, CallMethodWithErrorResponse(_, _, _))
      .WillRepeatedly([&](dbus::MethodCall* method_call, int timeout_ms,
                          dbus::ObjectProxy::ResponseOrErrorCallback callback) {
        OnWatcherProxyCall(&registered_service1, true, method_call, timeout_ms,
                           std::move(callback));
      });
  EXPECT_CALL(*watcher_proxy2, CallMethodWithErrorResponse(_, _, _))
      .WillRepeatedly([&](dbus::MethodCall* method_call, int timeout_ms,
                          dbus::ObjectProxy::ResponseOrErrorCallback callback) {
        OnWatcherProxyCall(&registered_service2, true, method_call, timeout_ms,
                           std::move(callback));
      });

  TestDelegate delegate1;
  auto status_icon1 = base::MakeRefCounted<StatusIconLinuxDbus>(bus_);
  status_icon1->SetDelegate(&delegate1);

  TestDelegate delegate2;
  auto status_icon2 = base::MakeRefCounted<StatusIconLinuxDbus>(bus2);
  status_icon2->SetDelegate(&delegate2);

  task_environment_.RunUntilIdle();

  EXPECT_EQ(registered_service1, ":1.100");
  EXPECT_EQ(registered_service2, ":1.101");
  EXPECT_NE(registered_service1, registered_service2);
}

// Regression test for https://crbug.com/580998950: the item must be registered
// once a StatusNotifierWatcher appears after the status icon was created.
TEST_F(StatusIconLinuxDbusTest, RegisterWhenWatcherAppearsLater) {
  bool watcher_has_owner = false;
  std::string registered_service;

  EXPECT_CALL(*bus_proxy_, CallMethodWithErrorResponse(_, _, _))
      .WillRepeatedly([&](dbus::MethodCall* method_call, int timeout_ms,
                          dbus::ObjectProxy::ResponseOrErrorCallback callback) {
        OnBusProxyCall(watcher_has_owner, method_call, timeout_ms,
                       std::move(callback));
      });
  EXPECT_CALL(*exported_item_object_, ExportMethod(_, _, _, _))
      .WillRepeatedly(
          [](const std::string& interface_name, const std::string& method_name,
             dbus::ExportedObject::MethodCallCallback callback,
             dbus::ExportedObject::OnExportedCallback on_exported_callback) {
            std::move(on_exported_callback)
                .Run(interface_name, method_name, true);
          });
  EXPECT_CALL(*watcher_proxy_, CallMethodWithErrorResponse(_, _, _))
      .WillRepeatedly([&](dbus::MethodCall* method_call, int timeout_ms,
                          dbus::ObjectProxy::ResponseOrErrorCallback callback) {
        OnWatcherProxyCall(&registered_service, true, method_call, timeout_ms,
                           std::move(callback));
      });

  TestDelegate delegate;
  auto status_icon = base::MakeRefCounted<StatusIconLinuxDbus>(bus_);
  status_icon->SetDelegate(&delegate);
  ASSERT_TRUE(base::test::RunUntil([&] { return delegate.delayed_count(); }));

  EXPECT_TRUE(registered_service.empty());
  EXPECT_EQ(delegate.delayed_count(), 1);
  EXPECT_EQ(delegate.initialized_count(), 0);
  EXPECT_EQ(delegate.failed_count(), 0);

  // The watcher appears.
  watcher_has_owner = true;
  ASSERT_TRUE(name_owner_changed_callback_);
  name_owner_changed_callback_.Run("", ":1.200");
  ASSERT_TRUE(
      base::test::RunUntil([&] { return delegate.initialized_count(); }));

  EXPECT_EQ(registered_service, ":1.100");
  EXPECT_EQ(delegate.delayed_count(), 1);
  EXPECT_EQ(delegate.initialized_count(), 1);
  EXPECT_EQ(delegate.failed_count(), 0);

  // The item is registered again with a new watcher.
  registered_service.clear();
  name_owner_changed_callback_.Run(":1.200", "");
  name_owner_changed_callback_.Run("", ":1.201");
  ASSERT_TRUE(
      base::test::RunUntil([&] { return delegate.initialized_count() == 2; }));
  EXPECT_EQ(registered_service, ":1.100");
  EXPECT_EQ(delegate.failed_count(), 0);
}

// The item must be registered once a StatusNotifierHost registers with a
// StatusNotifierWatcher that had none when the status icon was created.
TEST_F(StatusIconLinuxDbusTest, RegisterWhenHostRegistersLater) {
  bool host_registered = false;
  std::string registered_service;

  EXPECT_CALL(*exported_item_object_, ExportMethod(_, _, _, _))
      .WillRepeatedly(
          [](const std::string& interface_name, const std::string& method_name,
             dbus::ExportedObject::MethodCallCallback callback,
             dbus::ExportedObject::OnExportedCallback on_exported_callback) {
            std::move(on_exported_callback)
                .Run(interface_name, method_name, true);
          });
  EXPECT_CALL(*watcher_proxy_, CallMethodWithErrorResponse(_, _, _))
      .WillRepeatedly([&](dbus::MethodCall* method_call, int timeout_ms,
                          dbus::ObjectProxy::ResponseOrErrorCallback callback) {
        OnWatcherProxyCall(&registered_service, host_registered, method_call,
                           timeout_ms, std::move(callback));
      });

  TestDelegate delegate;
  auto status_icon = base::MakeRefCounted<StatusIconLinuxDbus>(bus_);
  status_icon->SetDelegate(&delegate);
  ASSERT_TRUE(base::test::RunUntil([&] { return delegate.delayed_count(); }));

  EXPECT_TRUE(registered_service.empty());
  EXPECT_EQ(delegate.delayed_count(), 1);
  EXPECT_EQ(delegate.failed_count(), 0);

  // A host registers.
  host_registered = true;
  ASSERT_TRUE(host_registered_callback_);
  dbus::Signal signal("org.kde.StatusNotifierWatcher",
                      "StatusNotifierHostRegistered");
  host_registered_callback_.Run(&signal);
  ASSERT_TRUE(
      base::test::RunUntil([&] { return delegate.initialized_count(); }));

  EXPECT_EQ(registered_service, ":1.100");
  EXPECT_EQ(delegate.initialized_count(), 1);
  EXPECT_EQ(delegate.failed_count(), 0);
}

TEST_F(StatusIconLinuxDbusTest, RefreshSendsPropertiesNotLayout) {
  EXPECT_CALL(*exported_item_object_, ExportMethod(_, _, _, _))
      .WillRepeatedly(
          [](const std::string& interface_name, const std::string& method_name,
             dbus::ExportedObject::MethodCallCallback callback,
             dbus::ExportedObject::OnExportedCallback on_exported_callback) {
            std::move(on_exported_callback)
                .Run(interface_name, method_name, true);
          });

  ui::SimpleMenuModel submenu(nullptr);
  submenu.AddItem(5, u"Sub item");
  ui::SimpleMenuModel menu_model(nullptr);
  menu_model.AddItem(1, u"Item 1");
  menu_model.AddItem(2, u"Item 2");

  TestDelegate delegate;
  delegate.set_menu_model(&menu_model);
  auto status_icon = base::MakeRefCounted<StatusIconLinuxDbus>(bus_);
  status_icon->SetDelegate(&delegate);
  task_environment_.RunUntilIdle();

  std::vector<std::string> menu_signals;
  std::string last_signal;
  EXPECT_CALL(*exported_menu_object_, SendSignal(_))
      .WillRepeatedly([&](dbus::Signal* signal) {
        menu_signals.push_back(signal->GetMember());
        last_signal = signal->ToString();
      });

  // A property change is sent as an ItemsPropertiesUpdated signal.
  menu_model.SetEnabledAt(1, false);
  status_icon->RefreshPlatformContextMenu();
  EXPECT_EQ(menu_signals, std::vector<std::string>{"ItemsPropertiesUpdated"});
  EXPECT_NE(last_signal.find("enabled"), std::string::npos);

  // A new model is sent as a LayoutUpdated signal.
  menu_signals.clear();
  menu_model.AddItem(3, u"Item 3");
  status_icon->UpdatePlatformContextMenu(&menu_model);
  EXPECT_EQ(menu_signals, std::vector<std::string>{"LayoutUpdated"});

  // Properties of the new item can be updated too.
  menu_signals.clear();
  menu_model.SetLabel(2, u"New item 3");
  status_icon->RefreshPlatformContextMenu();
  EXPECT_EQ(menu_signals, std::vector<std::string>{"ItemsPropertiesUpdated"});
  EXPECT_NE(last_signal.find("New item 3"), std::string::npos);

  // A refresh without property changes sends nothing.
  menu_signals.clear();
  status_icon->RefreshPlatformContextMenu();
  EXPECT_TRUE(menu_signals.empty());

  // Properties of submenu items are updated too.
  menu_model.AddSubMenu(4, u"Submenu", &submenu);
  status_icon->UpdatePlatformContextMenu(&menu_model);
  menu_signals.clear();
  submenu.SetLabel(0, u"New sub item");
  status_icon->RefreshPlatformContextMenu();
  EXPECT_EQ(menu_signals, std::vector<std::string>{"ItemsPropertiesUpdated"});
  EXPECT_NE(last_signal.find("New sub item"), std::string::npos);
}

// ItemIsMenu must be true when there is no click action, so that hosts show
// the menu on a primary click instead of calling Activate().
TEST_F(StatusIconLinuxDbusTest, ItemIsMenuWithoutClickAction) {
  std::map<std::pair<std::string, std::string>,
           dbus::ExportedObject::MethodCallCallback>
      callbacks;
  EXPECT_CALL(*exported_item_object_, ExportMethod(_, _, _, _))
      .WillRepeatedly(
          [&](const std::string& interface_name, const std::string& method_name,
              dbus::ExportedObject::MethodCallCallback callback,
              dbus::ExportedObject::OnExportedCallback on_exported_callback) {
            callbacks[{interface_name, method_name}] = callback;
            std::move(on_exported_callback)
                .Run(interface_name, method_name, true);
          });

  TestDelegate delegate;
  auto status_icon = base::MakeRefCounted<StatusIconLinuxDbus>(bus_);
  status_icon->SetDelegate(&delegate);
  ASSERT_TRUE(
      base::test::RunUntil([&] { return delegate.initialized_count(); }));

  auto get_callback = callbacks[{"org.freedesktop.DBus.Properties", "Get"}];
  ASSERT_TRUE(get_callback);
  auto get_item_is_menu = [&] {
    dbus::MethodCall method_call("org.freedesktop.DBus.Properties", "Get");
    method_call.SetSerial(1);
    dbus::MessageWriter writer(&method_call);
    writer.AppendString("org.kde.StatusNotifierItem");
    writer.AppendString("ItemIsMenu");
    base::test::TestFuture<std::unique_ptr<dbus::Response>> future;
    get_callback.Run(&method_call, future.GetCallback());
    std::unique_ptr<dbus::Response> response = future.Take();
    EXPECT_TRUE(response);
    bool value = false;
    if (response) {
      dbus::MessageReader reader(response.get());
      EXPECT_TRUE(reader.PopVariantOfBool(&value));
    }
    return value;
  };
  EXPECT_TRUE(get_item_is_menu());

  std::vector<std::string> property_signals;
  EXPECT_CALL(*exported_item_object_, SendSignal(_))
      .WillRepeatedly([&](dbus::Signal* signal) {
        if (signal->GetMember() == "PropertiesChanged") {
          property_signals.push_back(signal->ToString());
        }
      });

  // Gaining a click action clears ItemIsMenu and notifies the host.
  delegate.set_has_click_action(true);
  status_icon->UpdatePlatformContextMenu(nullptr);
  EXPECT_FALSE(get_item_is_menu());
  ASSERT_FALSE(property_signals.empty());
  EXPECT_NE(property_signals.back().find("ItemIsMenu"), std::string::npos);
}

// Vector icons are written as symbolic SVGs that fill with currentColor in the
// "ColorScheme-Text" class, since KDE recolors only such elements.
TEST_F(StatusIconLinuxDbusTest, VectorIconIsSymbolicSvg) {
  std::map<std::pair<std::string, std::string>,
           dbus::ExportedObject::MethodCallCallback>
      callbacks;
  EXPECT_CALL(*exported_item_object_, ExportMethod(_, _, _, _))
      .WillRepeatedly(
          [&](const std::string& interface_name, const std::string& method_name,
              dbus::ExportedObject::MethodCallCallback callback,
              dbus::ExportedObject::OnExportedCallback on_exported_callback) {
            callbacks[{interface_name, method_name}] = callback;
            std::move(on_exported_callback)
                .Run(interface_name, method_name, true);
          });

  const gfx::PathElement path[] = {
      gfx::CANVAS_DIMENSIONS, 16, gfx::MOVE_TO,   2,  2,
      gfx::H_LINE_TO,         14, gfx::V_LINE_TO, 14, gfx::CLOSE};
  const gfx::VectorIconRep reps[] = {{path}};
  const gfx::VectorIcon icon(reps, std::size(reps), "test");

  TestDelegate delegate;
  delegate.set_icon(&icon);
  auto status_icon = base::MakeRefCounted<StatusIconLinuxDbus>(bus_);
  status_icon->SetDelegate(&delegate);
  ASSERT_TRUE(
      base::test::RunUntil([&] { return delegate.initialized_count(); }));

  auto get_callback = callbacks[{"org.freedesktop.DBus.Properties", "Get"}];
  ASSERT_TRUE(get_callback);
  auto get_string_property = [&](const std::string& property) {
    dbus::MethodCall method_call("org.freedesktop.DBus.Properties", "Get");
    method_call.SetSerial(1);
    dbus::MessageWriter writer(&method_call);
    writer.AppendString("org.kde.StatusNotifierItem");
    writer.AppendString(property);
    base::test::TestFuture<std::unique_ptr<dbus::Response>> future;
    get_callback.Run(&method_call, future.GetCallback());
    std::unique_ptr<dbus::Response> response = future.Take();
    std::string value;
    if (response) {
      dbus::MessageReader reader(response.get());
      EXPECT_TRUE(reader.PopVariantOfString(&value));
    }
    return value;
  };
  // The icon file is written asynchronously.
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !get_string_property("IconName").empty(); }));
  const std::string icon_name = get_string_property("IconName");
  ASSERT_TRUE(icon_name.ends_with("-symbolic"));

  std::string svg;
  ASSERT_TRUE(base::ReadFileToString(
      base::FilePath(get_string_property("IconThemePath"))
          .Append(icon_name + ".svg"),
      &svg));
  EXPECT_NE(svg.find("<style id=\"current-color-scheme\""), std::string::npos);
  EXPECT_NE(svg.find("<g class=\"ColorScheme-Text\" fill=\"currentColor\">"),
            std::string::npos);
  EXPECT_NE(svg.find("<path"), std::string::npos);
  EXPECT_NE(svg.find("</g></svg>"), std::string::npos);
}
