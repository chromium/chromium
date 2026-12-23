// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/notifications/notification_platform_bridge_linux.h"

#include <dbus/dbus-shared.h>

#include <array>
#include <map>
#include <memory>
#include <optional>
#include <vector>

#include "base/environment.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/number_formatting.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/nix/xdg_util.h"
#include "base/scoped_environment_variable_override.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/lifetime/termination_notification.h"
#include "chrome/browser/notifications/notification_display_service_tester.h"
#include "chrome/browser/notifications/notification_test_util.h"
#include "chrome/browser/shell_integration_linux.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/web_applications/os_integration/os_integration_manager.h"
#include "chrome/browser/web_applications/os_integration/web_app_shortcut_linux.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/common/channel_info.h"
#include "chrome/common/chrome_paths_internal.h"
#include "chrome/common/notifications/notification_operation.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/dbus/xdg/portal.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_utils.h"
#include "dbus/mock_bus.h"
#include "dbus/object_proxy.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/re2/src/re2/re2.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_id.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/message_center/public/cpp/notification.h"
#include "ui/message_center/public/cpp/notification_delegate.h"

#if defined(USE_GSETTINGS)
#define G_SETTINGS_ENABLE_BACKEND 1
#include <gio/gio.h>
#include <gio/gsettingsbackend.h>

#include "ui/base/glib/scoped_gobject.h"
#endif

using message_center::ButtonInfo;
using message_center::Notification;
using message_center::SettingsButtonHandler;

namespace {

const char kFreedesktopNotificationsName[] = "org.freedesktop.Notifications";
const char kFreedesktopNotificationsPath[] = "/org/freedesktop/Notifications";

const char kPortalDesktopName[] = "org.freedesktop.portal.Desktop";
const char kPortalDesktopPath[] = "/org/freedesktop/portal/desktop";
const char kPortalNotificationInterface[] =
    "org.freedesktop.portal.Notification";

#if defined(USE_GSETTINGS)
constexpr char kGnomeNotificationsSchema[] = "org.gnome.desktop.notifications";
constexpr char kGnomeShowBannersKey[] = "show-banners";

ScopedGObject<GSettings> CreateMemorySettings(const char* schema_id) {
  GSettingsSchemaSource* source = g_settings_schema_source_get_default();
  if (!source) {
    return {};
  }
  std::unique_ptr<GSettingsSchema, decltype(&g_settings_schema_unref)> schema(
      g_settings_schema_source_lookup(source, schema_id, /*recursive=*/true),
      &g_settings_schema_unref);
  if (!schema) {
    return {};
  }
  ScopedGObject<GSettingsBackend> backend =
      TakeGObject(g_memory_settings_backend_new());
  return TakeGObject(
      g_settings_new_full(schema.get(), backend.get(), /*path=*/nullptr));
}
#endif

class NotificationBuilder {
 public:
  explicit NotificationBuilder(const std::string& id,
                               const message_center::NotifierId& notifier_id =
                                   message_center::NotifierId(GURL()))
      : notification_(message_center::NOTIFICATION_TYPE_SIMPLE,
                      id,
                      std::u16string(),
                      std::u16string(),
                      ui::ImageModel(),
                      std::u16string(),
                      GURL(),
                      notifier_id,
                      message_center::RichNotificationData(),
                      new message_center::NotificationDelegate()) {
    notification_.set_settings_button_handler(SettingsButtonHandler::DELEGATE);
  }

  Notification GetResult() { return notification_; }

  NotificationBuilder& SetIcon(const gfx::Image& icon) {
    notification_.set_icon(ui::ImageModel::FromImage(icon));
    return *this;
  }

  NotificationBuilder& SetImage(const gfx::Image& image) {
    notification_.SetImage(image);
    return *this;
  }

  NotificationBuilder& SetItems(
      const std::vector<message_center::NotificationItem>& items) {
    notification_.set_items(items);
    return *this;
  }

  NotificationBuilder& SetMessage(const std::u16string& message) {
    notification_.set_message(message);
    return *this;
  }

  NotificationBuilder& SetNeverTimeout(bool never_timeout) {
    notification_.set_never_timeout(never_timeout);
    return *this;
  }

  NotificationBuilder& SetOriginUrl(const GURL& origin_url) {
    notification_.set_origin_url(origin_url);
    return *this;
  }

  NotificationBuilder& SetPriority(int priority) {
    notification_.set_priority(priority);
    return *this;
  }

  NotificationBuilder& SetProgress(int progress) {
    notification_.set_progress(progress);
    return *this;
  }

  NotificationBuilder& SetRenotify(bool renotify) {
    notification_.set_renotify(renotify);
    return *this;
  }

  NotificationBuilder& SetSettingsButtonHandler(SettingsButtonHandler handler) {
    notification_.set_settings_button_handler(handler);
    return *this;
  }

  NotificationBuilder& SetSilent(bool silent) {
    notification_.set_silent(silent);
    return *this;
  }

  NotificationBuilder& SetSystemPriority() {
    notification_.SetSystemPriority();
    return *this;
  }

  NotificationBuilder& SetTitle(const std::u16string& title) {
    notification_.set_title(title);
    return *this;
  }

  NotificationBuilder& SetType(message_center::NotificationType type) {
    notification_.set_type(type);
    return *this;
  }

  NotificationBuilder& AddButton(const ButtonInfo& button) {
    auto buttons = notification_.buttons();
    buttons.push_back(button);
    notification_.set_buttons(buttons);
    return *this;
  }

 private:
  Notification notification_;
};

struct NotificationRequest {
  struct Action {
    std::string id;
    std::string label;
  };

  std::string app_name;
  uint32_t replaces_id = 0;
  std::string summary;
  std::string body;
  std::string desktop_entry;
  std::string kde_origin_name;
  std::vector<Action> actions;
  int32_t expire_timeout = 0;
  bool silent = false;
  std::string app_icon;
  std::string image_path;
  uint8_t urgency = 0;
};

struct TestParams {
  TestParams()
      : capabilities{"actions", "body", "body-hyperlinks", "body-images",
                     "body-markup"},
        server_name("NPBL_unittest"),
        server_version("1.0") {}

  TestParams& SetFdoNameHasOwner(bool new_fdo_name_has_owner) {
    this->fdo_name_has_owner = new_fdo_name_has_owner;
    return *this;
  }

  TestParams& SetPortalNameHasOwner(bool new_portal_name_has_owner) {
    this->portal_name_has_owner = new_portal_name_has_owner;
    return *this;
  }

  TestParams& SetFdoActivatable(bool new_fdo_activatable) {
    this->fdo_activatable = new_fdo_activatable;
    return *this;
  }

  TestParams& SetPortalActivatable(bool new_portal_activatable) {
    this->portal_activatable = new_portal_activatable;
    return *this;
  }

  TestParams& SetCapabilities(
      const std::vector<std::string>& new_capabilities) {
    this->capabilities = new_capabilities;
    return *this;
  }

  TestParams& SetServerName(const std::string& new_server_name) {
    this->server_name = new_server_name;
    return *this;
  }

  TestParams& SetServerVersion(const std::string& new_server_version) {
    this->server_version = new_server_version;
    return *this;
  }

  TestParams& SetExpectInitSuccess(bool new_expect_init_success) {
    this->expect_init_success = new_expect_init_success;
    return *this;
  }

  TestParams& SetConnectSignals(bool new_connect_signals) {
    this->connect_signals = new_connect_signals;
    return *this;
  }

  bool fdo_name_has_owner = true;
  bool portal_name_has_owner = false;
  bool fdo_activatable = false;
  bool portal_activatable = false;
  std::vector<std::string> capabilities;
  std::string server_name;
  std::string server_version;
  bool expect_init_success = true;
  bool connect_signals = true;
};

NotificationRequest ParseRequest(dbus::MethodCall* method_call) {
  // The "Notify" message must have type (susssasa{sv}i).
  // https://developer.gnome.org/notification-spec/#command-notify
  NotificationRequest request;

  dbus::MessageReader reader(method_call);
  std::string str;
  EXPECT_TRUE(reader.PopString(&request.app_name));     // app_name
  EXPECT_TRUE(reader.PopUint32(&request.replaces_id));  // replaces_id
  EXPECT_TRUE(reader.PopString(&request.app_icon));     // app_icon
  EXPECT_TRUE(reader.PopString(&request.summary));      // summary
  EXPECT_TRUE(reader.PopString(&request.body));         // body

  {
    dbus::MessageReader actions_reader(nullptr);
    EXPECT_TRUE(reader.PopArray(&actions_reader));
    while (actions_reader.HasMoreData()) {
      // Actions come in pairs.
      std::string id;
      std::string label;
      EXPECT_TRUE(actions_reader.PopString(&id));
      EXPECT_TRUE(actions_reader.PopString(&label));
      request.actions.push_back({id, label});
    }
  }

  {
    dbus::MessageReader hints_reader(nullptr);
    EXPECT_TRUE(reader.PopArray(&hints_reader));
    while (hints_reader.HasMoreData()) {
      dbus::MessageReader dict_entry_reader(nullptr);
      EXPECT_TRUE(hints_reader.PopDictEntry(&dict_entry_reader));
      EXPECT_TRUE(dict_entry_reader.PopString(&str));
      dbus::MessageReader variant_reader(nullptr);
      if (str == "suppress-sound") {
        bool suppress_sound;
        EXPECT_TRUE(dict_entry_reader.PopVariantOfBool(&suppress_sound));
        request.silent = suppress_sound;
      } else if (str == "urgency") {
        EXPECT_TRUE(dict_entry_reader.PopVariantOfByte(&request.urgency));
      } else if (str == "desktop-entry") {
        EXPECT_TRUE(
            dict_entry_reader.PopVariantOfString(&request.desktop_entry));
      } else if (str == "x-kde-origin-name") {
        std::string x_kde_origin_name;
        EXPECT_TRUE(dict_entry_reader.PopVariantOfString(&x_kde_origin_name));
        request.kde_origin_name = x_kde_origin_name;
      } else if (str == "image-path") {
        EXPECT_TRUE(dict_entry_reader.PopVariantOfString(&request.image_path));
      } else {
        EXPECT_TRUE(dict_entry_reader.PopVariant(&variant_reader));
      }
      EXPECT_FALSE(dict_entry_reader.HasMoreData());
    }
  }

  EXPECT_TRUE(reader.PopInt32(&request.expire_timeout));
  EXPECT_FALSE(reader.HasMoreData());

  return request;
}

std::unique_ptr<dbus::Response> GetIdResponse(uint32_t id) {
  std::unique_ptr<dbus::Response> response = dbus::Response::CreateEmpty();
  dbus::MessageWriter writer(response.get());
  writer.AppendUint32(id);
  return response;
}

class FakeDBusProxy : public dbus::ObjectProxy {
 public:
  FakeDBusProxy(dbus::Bus* bus, const dbus::ObjectPath& object_path)
      : dbus::ObjectProxy(bus, DBUS_SERVICE_DBUS, object_path, 0) {}

  void CallMethod(dbus::MethodCall* method_call,
                  int timeout_ms,
                  ResponseCallback callback) override {
    if (method_call->GetMember() == "NameHasOwner") {
      dbus::MessageReader reader(method_call);
      std::string service_name;
      bool has_owner = fdo_name_has_owner_;
      if (reader.PopString(&service_name)) {
        if (service_name == kPortalDesktopName) {
          has_owner = portal_name_has_owner_;
        } else if (service_name == kFreedesktopNotificationsName) {
          has_owner = fdo_name_has_owner_;
        }
      }
      auto response = dbus::Response::CreateEmpty();
      dbus::MessageWriter writer(response.get());
      writer.AppendBool(has_owner);
      std::move(callback).Run(response.get());
      return;
    }

    if (method_call->GetMember() == "ListActivatableNames") {
      auto response = dbus::Response::CreateEmpty();
      dbus::MessageWriter writer(response.get());
      std::vector<std::string> activatable_names;
      if (fdo_activatable_) {
        activatable_names.push_back(kFreedesktopNotificationsName);
      }
      if (portal_activatable_) {
        activatable_names.push_back(kPortalDesktopName);
      }
      writer.AppendArrayOfStrings(activatable_names);
      std::move(callback).Run(response.get());
      return;
    }

    FAIL() << "Unexpected method call: " << method_call->ToString();
  }

  void CallMethodWithErrorResponse(dbus::MethodCall* method_call,
                                   int timeout_ms,
                                   ResponseOrErrorCallback callback) override {
    if (method_call->GetMember() == "StartServiceByName") {
      auto response = dbus::Response::CreateEmpty();
      dbus::MessageWriter writer(response.get());
      writer.AppendUint32(DBUS_START_REPLY_SUCCESS);
      std::move(callback).Run(response.get(), nullptr);
      return;
    }

    FAIL() << "Unexpected method call with error response: "
           << method_call->ToString();
  }

  void SetFdoNameHasOwner(bool has_owner) { fdo_name_has_owner_ = has_owner; }
  void SetPortalNameHasOwner(bool has_owner) {
    portal_name_has_owner_ = has_owner;
  }
  void SetFdoActivatable(bool activatable) { fdo_activatable_ = activatable; }
  void SetPortalActivatable(bool activatable) {
    portal_activatable_ = activatable;
  }

 protected:
  ~FakeDBusProxy() override = default;

 private:
  bool fdo_name_has_owner_ = true;
  bool portal_name_has_owner_ = false;
  bool fdo_activatable_ = false;
  bool portal_activatable_ = false;
};

struct PortalNotificationRequest {
  struct Button {
    std::string action;
    std::string label;
    std::string purpose;
  };

  std::string id;
  std::string title;
  std::string body;
  std::string markup_body;
  std::string priority;
  std::string default_action;
  std::string category;
  std::string sound;
  std::vector<std::string> display_hints;
  std::vector<Button> buttons;
  std::vector<uint8_t> icon_bytes;
  bool icon_has_fd = false;
};

PortalNotificationRequest ParsePortalRequest(dbus::MethodCall* method_call) {
  PortalNotificationRequest request;
  dbus::MessageReader reader(method_call);
  EXPECT_TRUE(reader.PopString(&request.id));

  dbus::MessageReader dict_reader(nullptr);
  EXPECT_TRUE(reader.PopArray(&dict_reader));
  while (dict_reader.HasMoreData()) {
    dbus::MessageReader entry_reader(nullptr);
    EXPECT_TRUE(dict_reader.PopDictEntry(&entry_reader));
    std::string key;
    EXPECT_TRUE(entry_reader.PopString(&key));

    if (key == "title") {
      EXPECT_TRUE(entry_reader.PopVariantOfString(&request.title));
    } else if (key == "body") {
      EXPECT_TRUE(entry_reader.PopVariantOfString(&request.body));
    } else if (key == "markup-body") {
      EXPECT_TRUE(entry_reader.PopVariantOfString(&request.markup_body));
    } else if (key == "priority") {
      EXPECT_TRUE(entry_reader.PopVariantOfString(&request.priority));
    } else if (key == "default-action") {
      EXPECT_TRUE(entry_reader.PopVariantOfString(&request.default_action));
    } else if (key == "category") {
      EXPECT_TRUE(entry_reader.PopVariantOfString(&request.category));
    } else if (key == "sound") {
      EXPECT_TRUE(entry_reader.PopVariantOfString(&request.sound));
    } else if (key == "display-hint") {
      dbus::MessageReader variant_reader(nullptr);
      EXPECT_TRUE(entry_reader.PopVariant(&variant_reader));
      EXPECT_TRUE(variant_reader.PopArrayOfStrings(&request.display_hints));
    } else if (key == "icon") {
      dbus::MessageReader variant_reader(nullptr);
      EXPECT_TRUE(entry_reader.PopVariant(&variant_reader));
      dbus::MessageReader tuple_reader(nullptr);
      EXPECT_TRUE(variant_reader.PopStruct(&tuple_reader));
      std::string type;
      EXPECT_TRUE(tuple_reader.PopString(&type));
      if (type == "bytes") {
        dbus::MessageReader bytes_variant_reader(nullptr);
        EXPECT_TRUE(tuple_reader.PopVariant(&bytes_variant_reader));
        base::span<const uint8_t> bytes_span;
        EXPECT_TRUE(bytes_variant_reader.PopArrayOfBytes(&bytes_span));
        if (!bytes_span.empty()) {
          request.icon_bytes.assign(bytes_span.begin(), bytes_span.end());
        }
      } else if (type == "file-descriptor") {
        dbus::MessageReader fd_variant_reader(nullptr);
        EXPECT_TRUE(tuple_reader.PopVariant(&fd_variant_reader));
        base::ScopedFD fd;
        EXPECT_TRUE(fd_variant_reader.PopFileDescriptor(&fd));
        request.icon_has_fd = fd.is_valid();
      }
    } else if (key == "buttons") {
      dbus::MessageReader variant_reader(nullptr);
      EXPECT_TRUE(entry_reader.PopVariant(&variant_reader));
      dbus::MessageReader buttons_array_reader(nullptr);
      EXPECT_TRUE(variant_reader.PopArray(&buttons_array_reader));
      while (buttons_array_reader.HasMoreData()) {
        dbus::MessageReader button_dict_reader(nullptr);
        EXPECT_TRUE(buttons_array_reader.PopArray(&button_dict_reader));
        PortalNotificationRequest::Button button;
        while (button_dict_reader.HasMoreData()) {
          dbus::MessageReader button_entry_reader(nullptr);
          EXPECT_TRUE(button_dict_reader.PopDictEntry(&button_entry_reader));
          std::string button_key;
          EXPECT_TRUE(button_entry_reader.PopString(&button_key));
          if (button_key == "action") {
            EXPECT_TRUE(button_entry_reader.PopVariantOfString(&button.action));
          } else if (button_key == "label") {
            EXPECT_TRUE(button_entry_reader.PopVariantOfString(&button.label));
          } else if (button_key == "purpose") {
            EXPECT_TRUE(
                button_entry_reader.PopVariantOfString(&button.purpose));
          }
        }
        request.buttons.push_back(button);
      }
    } else {
      dbus::MessageReader variant_reader(nullptr);
      EXPECT_TRUE(entry_reader.PopVariant(&variant_reader));
    }
  }
  return request;
}

class FakePortalNotificationProxy : public dbus::ObjectProxy {
 public:
  using AddNotificationCallback =
      base::RepeatingCallback<void(const PortalNotificationRequest&)>;

  FakePortalNotificationProxy(dbus::Bus* bus,
                              const dbus::ObjectPath& object_path)
      : dbus::ObjectProxy(bus, kPortalDesktopName, object_path, 0) {}

  void CallMethodWithErrorResponse(dbus::MethodCall* method_call,
                                   int timeout_ms,
                                   ResponseOrErrorCallback callback) override {
    if (method_call->GetInterface() == "org.freedesktop.DBus.Properties" &&
        method_call->GetMember() == "Get") {
      dbus::MessageReader reader(method_call);
      std::string iface, prop;
      if (reader.PopString(&iface) && reader.PopString(&prop)) {
        if (iface == kPortalNotificationInterface && prop == "version") {
          // The version must be obtained through
          // dbus_xdg::RequestXdgDesktopPortal(), which registers the app with
          // the portal before the portal is first used.
          ADD_FAILURE() << "Portal version queried directly";
          method_call->SetSerial(1);
          auto error_response = dbus::ErrorResponse::FromMethodCall(
              method_call, "org.freedesktop.DBus.Error.UnknownProperty",
              "Property not found");
          std::move(callback).Run(nullptr, error_response.get());
          return;
        }
        if (iface == kPortalNotificationInterface &&
            prop == "SupportedOptions") {
          auto response = dbus::Response::CreateEmpty();
          dbus::MessageWriter writer(response.get());
          dbus::MessageWriter variant_writer(nullptr);
          writer.OpenVariant("a{sv}", &variant_writer);
          dbus::MessageWriter dict_writer(nullptr);
          variant_writer.OpenArray("{sv}", &dict_writer);

          dbus::MessageWriter cat_entry(nullptr);
          dict_writer.OpenDictEntry(&cat_entry);
          cat_entry.AppendString("category");
          dbus::MessageWriter cat_variant(nullptr);
          cat_entry.OpenVariant("as", &cat_variant);
          cat_variant.AppendArrayOfStrings(
              std::vector<std::string>{"browser.web-notification"});
          cat_entry.CloseContainer(&cat_variant);
          dict_writer.CloseContainer(&cat_entry);

          dbus::MessageWriter purp_entry(nullptr);
          dict_writer.OpenDictEntry(&purp_entry);
          purp_entry.AppendString("button-purpose");
          dbus::MessageWriter purp_variant(nullptr);
          purp_entry.OpenVariant("as", &purp_variant);
          purp_variant.AppendArrayOfStrings(
              std::vector<std::string>{"im.reply-with-text"});
          purp_entry.CloseContainer(&purp_variant);
          dict_writer.CloseContainer(&purp_entry);

          variant_writer.CloseContainer(&dict_writer);
          writer.CloseContainer(&variant_writer);
          std::move(callback).Run(response.get(), nullptr);
          return;
        }
      }
    }

    if (method_call->GetMember() == "AddNotification") {
      OnAddNotification(method_call, std::move(callback));
      return;
    }
    if (method_call->GetMember() == "RemoveNotification") {
      OnRemoveNotification(method_call, std::move(callback));
      return;
    }
    FAIL() << "Unexpected portal method call: " << method_call->ToString();
  }

  void ConnectToSignal(const std::string& interface_name,
                       const std::string& signal_name,
                       SignalCallback signal_callback,
                       OnConnectedCallback on_connected_callback) override {
    if (connect_signals_) {
      signal_callbacks_[signal_name] = signal_callback;
    }
    std::move(on_connected_callback)
        .Run(interface_name, signal_name, connect_signals_);
  }

  void FireActionInvoked(const std::string& portal_id,
                         const std::string& action,
                         const std::string& activation_token = "",
                         const std::string& reply_text = "",
                         bool include_target_param = false) {
    auto it = signal_callbacks_.find("ActionInvoked");
    ASSERT_NE(it, signal_callbacks_.end());

    dbus::Signal signal(kPortalNotificationInterface, "ActionInvoked");
    dbus::MessageWriter writer(&signal);
    writer.AppendString(portal_id);
    writer.AppendString(action);

    dbus::MessageWriter array_writer(nullptr);
    writer.OpenArray("v", &array_writer);

    if (include_target_param) {
      dbus::MessageWriter target_variant(nullptr);
      array_writer.OpenVariant("s", &target_variant);
      target_variant.AppendString("some_target");
      array_writer.CloseContainer(&target_variant);
    }

    // platform-data (variant holding a{sv})
    dbus::MessageWriter platform_variant(nullptr);
    array_writer.OpenVariant("a{sv}", &platform_variant);
    dbus::MessageWriter platform_dict(nullptr);
    platform_variant.OpenArray("{sv}", &platform_dict);
    if (!activation_token.empty()) {
      dbus::MessageWriter entry_writer(nullptr);
      platform_dict.OpenDictEntry(&entry_writer);
      entry_writer.AppendString("activation-token");
      dbus::MessageWriter token_variant(nullptr);
      entry_writer.OpenVariant("s", &token_variant);
      token_variant.AppendString(activation_token);
      entry_writer.CloseContainer(&token_variant);
      platform_dict.CloseContainer(&entry_writer);
    }
    platform_variant.CloseContainer(&platform_dict);
    array_writer.CloseContainer(&platform_variant);

    // user response for inline reply (variant holding string)
    if (!reply_text.empty()) {
      dbus::MessageWriter reply_variant(nullptr);
      array_writer.OpenVariant("s", &reply_variant);
      reply_variant.AppendString(reply_text);
      array_writer.CloseContainer(&reply_variant);
    }

    writer.CloseContainer(&array_writer);

    it->second.Run(&signal);
  }

  void SetAddNotificationCallback(AddNotificationCallback callback) {
    add_notification_callback_ = callback;
  }

  void SetConnectSignals(bool connect_signals) {
    connect_signals_ = connect_signals;
  }

  void SetPortalVersion(uint32_t version) { portal_version_ = version; }

  void SetVersionReadShouldFail(bool fail) { version_read_should_fail_ = fail; }

  // The version reported through the shared portal setup. 0 means the
  // interface is unavailable.
  uint32_t GetPortalVersionForRegistrar() const {
    return version_read_should_fail_ ? 0 : portal_version_;
  }

  void SetFailNextAddNotifications(int count) {
    fail_add_notification_count_ = count;
  }

  void SetSimulateAddNotificationError(bool simulate_error) {
    fail_add_notification_count_ = simulate_error ? 1000 : 0;
  }

  int add_notification_calls() const { return add_notification_calls_; }
  int remove_notification_calls() const { return remove_notification_calls_; }
  const std::string& last_removed_id() const { return last_removed_id_; }

 protected:
  ~FakePortalNotificationProxy() override = default;

 private:
  void OnAddNotification(dbus::MethodCall* method_call,
                         ResponseOrErrorCallback callback) {
    ++add_notification_calls_;
    if (fail_add_notification_count_ > 0) {
      --fail_add_notification_count_;
      method_call->SetSerial(1);
      auto error_response = dbus::ErrorResponse::FromMethodCall(
          method_call, "org.freedesktop.portal.Error.Failed",
          "Simulation error");
      std::move(callback).Run(nullptr, error_response.get());
      return;
    }
    PortalNotificationRequest request = ParsePortalRequest(method_call);
    if (add_notification_callback_) {
      add_notification_callback_.Run(request);
    }
    auto response = dbus::Response::CreateEmpty();
    std::move(callback).Run(response.get(), nullptr);
  }

  void OnRemoveNotification(dbus::MethodCall* method_call,
                            ResponseOrErrorCallback callback) {
    dbus::MessageReader reader(method_call);
    std::string id;
    EXPECT_TRUE(reader.PopString(&id));
    EXPECT_FALSE(reader.HasMoreData());

    last_removed_id_ = id;
    ++remove_notification_calls_;

    auto response = dbus::Response::CreateEmpty();
    std::move(callback).Run(response.get(), nullptr);
  }

  bool connect_signals_ = true;
  uint32_t portal_version_ = 2;
  bool version_read_should_fail_ = false;
  int fail_add_notification_count_ = 0;
  AddNotificationCallback add_notification_callback_;
  std::map<std::string, SignalCallback> signal_callbacks_;
  int add_notification_calls_ = 0;
  int remove_notification_calls_ = 0;
  std::string last_removed_id_;
};

class FakeNotificationProxy : public dbus::ObjectProxy {
 public:
  using NotifyCallback =
      base::RepeatingCallback<uint32_t(const NotificationRequest&)>;

  FakeNotificationProxy(dbus::Bus* bus, const dbus::ObjectPath& object_path)
      : dbus::ObjectProxy(bus, kFreedesktopNotificationsName, object_path, 0) {}

  void CallMethodWithErrorResponse(dbus::MethodCall* method_call,
                                   int timeout_ms,
                                   ResponseOrErrorCallback callback) override {
    if (method_call->GetMember() == "GetCapabilities") {
      auto response = dbus::Response::CreateEmpty();
      dbus::MessageWriter writer(response.get());
      writer.AppendArrayOfStrings(capabilities_);
      std::move(callback).Run(response.get(), nullptr);
      return;
    }

    if (method_call->GetMember() == "GetServerInformation") {
      auto response = dbus::Response::CreateEmpty();
      dbus::MessageWriter writer(response.get());
      writer.AppendString(server_name_);     // name
      writer.AppendString("chromium");       // vendor
      writer.AppendString(server_version_);  // version
      writer.AppendString("1.2");            // spec_version
      std::move(callback).Run(response.get(), nullptr);
      return;
    }

    if (method_call->GetMember() == "Notify") {
      OnNotify(method_call, std::move(callback));
      return;
    }

    if (method_call->GetMember() == "CloseNotification") {
      OnCloseNotification(method_call, std::move(callback));
      return;
    }

    FAIL() << "Unexpected method call: " << method_call->ToString();
  }

  void ConnectToSignal(const std::string& interface_name,
                       const std::string& signal_name,
                       SignalCallback signal_callback,
                       OnConnectedCallback on_connected_callback) override {
    if (connect_signals_) {
      signal_callbacks_[signal_name] = signal_callback;
    }
    std::move(on_connected_callback)
        .Run(interface_name, signal_name, connect_signals_);
  }

  void FireSignal(const std::string& signal_name, dbus::Signal* signal) {
    auto it = signal_callbacks_.find(signal_name);
    ASSERT_NE(it, signal_callbacks_.end())
        << "Signal not connected: " << signal_name;
    it->second.Run(signal);
  }

  void SetCapabilities(const std::vector<std::string>& capabilities) {
    capabilities_ = capabilities;
  }

  void SetServerName(const std::string& server_name) {
    server_name_ = server_name;
  }

  void SetServerVersion(const std::string& server_version) {
    server_version_ = server_version;
  }

  void SetConnectSignals(bool connect_signals) {
    connect_signals_ = connect_signals;
  }

  void SetNotificationId(uint32_t id) { id_ = id; }

  void SetNotifyCallback(NotifyCallback callback) {
    notify_callback_ = callback;
  }

  // When set, replies to "Notify" are held until RunDeferredNotifyReplies().
  void SetDeferNotifyReplies(bool defer) { defer_notify_replies_ = defer; }

  // Sends the held "Notify" replies in the order the calls were made.
  void RunDeferredNotifyReplies() {
    auto replies = std::move(deferred_notify_replies_);
    deferred_notify_replies_.clear();
    for (auto& [callback, id] : replies) {
      auto response = GetIdResponse(id);
      std::move(callback).Run(response.get(), nullptr);
    }
  }

  const std::vector<NotificationRequest>& requests() const { return requests_; }
  int notify_calls() const { return notify_calls_; }
  int close_calls() const { return close_calls_; }
  uint32_t last_closed_id() const { return last_closed_id_; }

 protected:
  ~FakeNotificationProxy() override = default;

 private:
  void OnNotify(dbus::MethodCall* method_call,
                ResponseOrErrorCallback callback) {
    ++notify_calls_;
    NotificationRequest request = ParseRequest(method_call);
    uint32_t id = id_;
    if (notify_callback_) {
      id = notify_callback_.Run(request);
    }
    requests_.push_back(std::move(request));

    if (defer_notify_replies_) {
      deferred_notify_replies_.emplace_back(std::move(callback), id);
      return;
    }

    auto response = GetIdResponse(id);
    std::move(callback).Run(response.get(), nullptr);
  }

  void OnCloseNotification(dbus::MethodCall* method_call,
                           ResponseOrErrorCallback callback) {
    // The "CloseNotification" message must have type (u).
    // https://developer.gnome.org/notification-spec/#command-close-notification

    dbus::MessageReader reader(method_call);
    uint32_t id;
    EXPECT_TRUE(reader.PopUint32(&id));
    EXPECT_FALSE(reader.HasMoreData());

    last_closed_id_ = id;
    ++close_calls_;

    auto response = dbus::Response::CreateEmpty();
    std::move(callback).Run(response.get(), nullptr);
  }

  std::vector<std::string> capabilities_;
  std::string server_name_;
  std::string server_version_;
  bool connect_signals_ = true;
  uint32_t id_ = 1;
  NotifyCallback notify_callback_;
  bool defer_notify_replies_ = false;
  std::vector<std::pair<ResponseOrErrorCallback, uint32_t>>
      deferred_notify_replies_;
  std::vector<NotificationRequest> requests_;
  std::map<std::string, SignalCallback> signal_callbacks_;

  int notify_calls_ = 0;
  int close_calls_ = 0;
  uint32_t last_closed_id_ = 0;
};

}  // namespace

class NotificationPlatformBridgeLinuxTest : public testing::Test {
 public:
  NotificationPlatformBridgeLinuxTest()
      : profile_manager_(TestingBrowserProcess::GetGlobal()) {}
  NotificationPlatformBridgeLinuxTest(
      const NotificationPlatformBridgeLinuxTest&) = delete;
  NotificationPlatformBridgeLinuxTest& operator=(
      const NotificationPlatformBridgeLinuxTest&) = delete;
  ~NotificationPlatformBridgeLinuxTest() override = default;

  Profile* profile() { return profile_; }

  void SetUp() override {
    testing::Test::SetUp();
    ASSERT_TRUE(profile_manager_.SetUp());
    profile_ = profile_manager_.CreateTestingProfile("Default");
    display_service_tester_ =
        std::make_unique<NotificationDisplayServiceTester>(profile());
    display_service_tester_->SetProcessNotificationOperationDelegate(
        base::BindRepeating(
            &NotificationPlatformBridgeLinuxTest::HandleOperation,
            base::Unretained(this)));
    mock_bus_ = base::MakeRefCounted<dbus::MockBus>(dbus::Bus::Options());
    EXPECT_CALL(*mock_bus_.get(), ListenForServiceOwnerChange)
        .Times(testing::AnyNumber());
    EXPECT_CALL(*mock_bus_.get(), UnlistenForServiceOwnerChange)
        .Times(testing::AnyNumber());
    fake_dbus_proxy_ = base::MakeRefCounted<FakeDBusProxy>(
        mock_bus_.get(), dbus::ObjectPath(DBUS_PATH_DBUS));
    fake_notification_proxy_ = base::MakeRefCounted<FakeNotificationProxy>(
        mock_bus_.get(), dbus::ObjectPath(kFreedesktopNotificationsPath));
    fake_portal_notification_proxy_ =
        base::MakeRefCounted<FakePortalNotificationProxy>(
            mock_bus_.get(), dbus::ObjectPath(kPortalDesktopPath));
  }

  void TearDown() override {
    if (notification_bridge_linux_) {
      notification_bridge_linux_->CleanUp();
    }
    content::RunAllTasksUntilIdle();
    notification_bridge_linux_.reset();
    display_service_tester_.reset();
    fake_dbus_proxy_.reset();
    fake_notification_proxy_ = nullptr;
    fake_portal_notification_proxy_ = nullptr;
    mock_bus_ = nullptr;
    dbus_xdg::SetPortalStateForTesting(dbus_xdg::PortalRegistrarState::kIdle);
  }

  void HandleOperation(NotificationOperation operation,
                       NotificationHandler::Type notification_type,
                       const GURL& origin,
                       const std::string& notification_id,
                       const std::optional<int>& action_index,
                       const std::optional<std::u16string>& reply,
                       const std::optional<bool>& by_user,
                       const std::optional<bool>& is_suspicious) {
    last_operation_ = operation;
    last_action_index_ = action_index;
    last_reply_ = reply;
  }

 protected:
  webapps::AppId InstallTestWebApp(Profile* target_profile,
                                   const std::string& name,
                                   const GURL& start_url) {
    web_app::OsIntegrationManager::ScopedSuppressForTesting os_hooks_suppress;
    if (!web_app::WebAppProvider::GetForWebApps(target_profile)
             ->is_registry_ready()) {
      web_app::test::AwaitStartWebAppProviderAndSubsystems(target_profile);
    }
    return web_app::test::InstallDummyWebApp(target_profile, name, start_url);
  }

  void CreateNotificationBridgeLinux(
      const TestParams& test_params,
      GSettings* notification_settings = nullptr) {
    test_params_ = test_params;

    EXPECT_CALL(
        *mock_bus_.get(),
        GetObjectProxy(DBUS_SERVICE_DBUS, dbus::ObjectPath(DBUS_PATH_DBUS)))
        .WillRepeatedly(testing::Return(fake_dbus_proxy_.get()));
    EXPECT_CALL(*mock_bus_.get(),
                GetObjectProxy(kFreedesktopNotificationsName,
                               dbus::ObjectPath(kFreedesktopNotificationsPath)))
        .WillRepeatedly(testing::Return(fake_notification_proxy_.get()));
    EXPECT_CALL(*mock_bus_.get(),
                GetObjectProxy(kPortalDesktopName,
                               dbus::ObjectPath(kPortalDesktopPath)))
        .WillRepeatedly(testing::Return(fake_portal_notification_proxy_.get()));

    fake_dbus_proxy_->SetFdoNameHasOwner(test_params.fdo_name_has_owner);
    fake_dbus_proxy_->SetPortalNameHasOwner(test_params.portal_name_has_owner);
    fake_dbus_proxy_->SetFdoActivatable(test_params.fdo_activatable);
    fake_dbus_proxy_->SetPortalActivatable(test_params.portal_activatable);

    fake_notification_proxy_->SetCapabilities(test_params.capabilities);
    fake_notification_proxy_->SetConnectSignals(test_params.connect_signals);

    fake_portal_notification_proxy_->SetConnectSignals(
        test_params.connect_signals);

    // The bridge sets up the portal through dbus_xdg::RequestXdgDesktopPortal,
    // so emulate the result of that setup here.
    if (test_params.portal_name_has_owner || test_params.portal_activatable) {
      dbus_xdg::SetPortalStateForTesting(
          dbus_xdg::PortalRegistrarState::kSuccess);
      dbus_xdg::SetPortalInterfaceVersionForTesting(
          kPortalNotificationInterface,
          fake_portal_notification_proxy_->GetPortalVersionForRegistrar());
    } else {
      dbus_xdg::SetPortalStateForTesting(
          dbus_xdg::PortalRegistrarState::kFailed);
    }
    EXPECT_CALL(*mock_bus_.get(), AssertOnOriginThread()).WillRepeatedly([] {});

    if (test_params.expect_init_success) {
      fake_notification_proxy_->SetServerName(test_params.server_name);
      fake_notification_proxy_->SetServerVersion(test_params.server_version);
    }

    notification_bridge_linux_ = base::WrapUnique(
        new NotificationPlatformBridgeLinux(mock_bus_, notification_settings));
    notification_bridge_linux_->SetReadyCallback(
        base::BindOnce(&NotificationPlatformBridgeLinuxTest::
                           MockableNotificationBridgeReadyCallback,
                       base::Unretained(this)));
    content::RunAllTasksUntilIdle();
    EXPECT_TRUE(ready_called_);
  }

  void SendActivationToken(uint32_t dbus_id, const std::string& token) {
    dbus::Signal signal(kFreedesktopNotificationsName, "ActivationToken");
    dbus::MessageWriter writer(&signal);
    writer.AppendUint32(dbus_id);
    writer.AppendString(token);
    fake_notification_proxy_->FireSignal("ActivationToken", &signal);
  }

  void InvokeAction(uint32_t dbus_id, const std::string& action) {
    dbus::Signal signal(kFreedesktopNotificationsName, "ActionInvoked");
    dbus::MessageWriter writer(&signal);
    writer.AppendUint32(dbus_id);
    writer.AppendString(action);
    fake_notification_proxy_->FireSignal("ActionInvoked", &signal);
  }

  void ReplyToNotification(uint32_t dbus_id, const std::string& message) {
    dbus::Signal signal(kFreedesktopNotificationsName, "NotificationReplied");
    dbus::MessageWriter writer(&signal);
    writer.AppendUint32(dbus_id);
    writer.AppendString(message);
    fake_notification_proxy_->FireSignal("NotificationReplied", &signal);
  }

  void NotificationClosed(uint32_t dbus_id, uint32_t reason) {
    dbus::Signal signal(kFreedesktopNotificationsName, "NotificationClosed");
    dbus::MessageWriter writer(&signal);
    writer.AppendUint32(dbus_id);
    writer.AppendUint32(reason);
    fake_notification_proxy_->FireSignal("NotificationClosed", &signal);
  }

  void SetGnomeShowBanners(std::optional<bool> show_banners) {
    notification_bridge_linux_->SetGnomeShowBannersForTesting(show_banners);
  }

  void CleanUpBridge() { notification_bridge_linux_->CleanUp(); }

  void MockableNotificationBridgeReadyCallback(bool success) {
    EXPECT_FALSE(ready_called_);
    ready_called_ = true;
    EXPECT_EQ(test_params_.expect_init_success, success);
  }

  content::BrowserTaskEnvironment task_environment_;
  scoped_refptr<dbus::MockBus> mock_bus_;
  scoped_refptr<FakeDBusProxy> fake_dbus_proxy_;
  scoped_refptr<FakeNotificationProxy> fake_notification_proxy_;
  scoped_refptr<FakePortalNotificationProxy> fake_portal_notification_proxy_;

  std::unique_ptr<NotificationPlatformBridgeLinux> notification_bridge_linux_;
  std::unique_ptr<NotificationDisplayServiceTester> display_service_tester_;

  std::optional<NotificationOperation> last_operation_;
  std::optional<int> last_action_index_;
  std::optional<std::u16string> last_reply_;
  TestParams test_params_;
  bool ready_called_ = false;
  TestingProfileManager profile_manager_;
  raw_ptr<TestingProfile> profile_ = nullptr;
};

TEST_F(NotificationPlatformBridgeLinuxTest, SetUpAndTearDown) {
  CreateNotificationBridgeLinux(TestParams());
}

TEST_F(NotificationPlatformBridgeLinuxTest, NotifyAndCloseFormat) {
  fake_notification_proxy_->SetNotificationId(1);

  CreateNotificationBridgeLinux(TestParams());
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("").GetResult(), nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(1, fake_notification_proxy_->notify_calls());

  notification_bridge_linux_->Close(profile(), "");
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(1, fake_notification_proxy_->close_calls());
  EXPECT_EQ(1u, fake_notification_proxy_->last_closed_id());
}

// Updates for a notification that arrive before the server has replied to the
// first "Notify" call must replace that notification rather than create a new
// one. Only the latest update is sent.
TEST_F(NotificationPlatformBridgeLinuxTest, UpdatesBeforeNotifyReplyReplace) {
  fake_notification_proxy_->SetNotificationId(5);
  fake_notification_proxy_->SetDeferNotifyReplies(true);

  CreateNotificationBridgeLinux(TestParams());
  for (const char16_t* message : {u"one", u"two", u"three"}) {
    notification_bridge_linux_->Display(
        NotificationHandler::Type::WEB_NON_PERSISTENT, profile(),
        NotificationBuilder("1").SetMessage(message).GetResult(), nullptr);
  }
  content::RunAllTasksUntilIdle();
  const auto& requests = fake_notification_proxy_->requests();
  ASSERT_EQ(1u, requests.size());
  EXPECT_EQ(0u, requests[0].replaces_id);
  EXPECT_EQ("one", requests[0].body);

  fake_notification_proxy_->RunDeferredNotifyReplies();
  content::RunAllTasksUntilIdle();
  ASSERT_EQ(2u, requests.size());
  EXPECT_EQ(5u, requests[1].replaces_id);
  EXPECT_EQ("three", requests[1].body);

  fake_notification_proxy_->RunDeferredNotifyReplies();
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(2, fake_notification_proxy_->notify_calls());
  EXPECT_EQ(0, fake_notification_proxy_->close_calls());

  notification_bridge_linux_->Close(profile(), "1");
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(1, fake_notification_proxy_->close_calls());
  EXPECT_EQ(5u, fake_notification_proxy_->last_closed_id());
}

// A notification closed before the server has replied to its "Notify" call
// must be closed on the server once the reply arrives.
TEST_F(NotificationPlatformBridgeLinuxTest, CloseBeforeNotifyReply) {
  fake_notification_proxy_->SetNotificationId(7);
  fake_notification_proxy_->SetDeferNotifyReplies(true);

  CreateNotificationBridgeLinux(TestParams());
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_NON_PERSISTENT, profile(),
      NotificationBuilder("1").SetMessage(u"one").GetResult(), nullptr);
  content::RunAllTasksUntilIdle();
  const auto& requests = fake_notification_proxy_->requests();
  ASSERT_EQ(1u, requests.size());
  EXPECT_EQ(0u, requests[0].replaces_id);
  EXPECT_EQ("one", requests[0].body);

  notification_bridge_linux_->Close(profile(), "1");
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(0, fake_notification_proxy_->close_calls());

  // A new notification with the same ID is independent of the closed one.
  fake_notification_proxy_->SetNotificationId(8);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_NON_PERSISTENT, profile(),
      NotificationBuilder("1").SetMessage(u"two").GetResult(), nullptr);
  content::RunAllTasksUntilIdle();
  ASSERT_EQ(2u, requests.size());
  EXPECT_EQ(0u, requests[1].replaces_id);
  EXPECT_EQ("two", requests[1].body);

  fake_notification_proxy_->RunDeferredNotifyReplies();
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(1, fake_notification_proxy_->close_calls());
  EXPECT_EQ(7u, fake_notification_proxy_->last_closed_id());

  std::set<std::string> displayed;
  notification_bridge_linux_->GetDisplayed(
      profile(), base::BindLambdaForTesting(
                     [&](std::set<std::string> set, bool supports_sync) {
                       displayed = std::move(set);
                     }));
  EXPECT_THAT(displayed, testing::UnorderedElementsAre("1"));

  notification_bridge_linux_->Close(profile(), "1");
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(2, fake_notification_proxy_->close_calls());
  EXPECT_EQ(8u, fake_notification_proxy_->last_closed_id());
}

TEST_F(NotificationPlatformBridgeLinuxTest, ProgressPercentageAddedToSummary) {
  fake_notification_proxy_->SetNotifyCallback(base::BindLambdaForTesting(
      [](const NotificationRequest& request) -> uint32_t {
        EXPECT_EQ(base::UTF16ToUTF8(base::FormatPercent(42)) + " - The Title",
                  request.summary);
        return 1;
      }));

  CreateNotificationBridgeLinux(TestParams());
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("")
          .SetType(message_center::NOTIFICATION_TYPE_PROGRESS)
          .SetProgress(42)
          .SetTitle(u"The Title")
          .GetResult(),
      nullptr);
  content::RunAllTasksUntilIdle();
}

TEST_F(NotificationPlatformBridgeLinuxTest, NotificationListItemsInBody) {
  fake_notification_proxy_->SetNotifyCallback(base::BindLambdaForTesting(
      [](const NotificationRequest& request) -> uint32_t {
        EXPECT_EQ("<b>abc</b> 123\n<b>d&lt;e&gt;f</b> 4&amp;6", request.body);
        return 1;
      }));

  CreateNotificationBridgeLinux(TestParams());
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("")
          .SetType(message_center::NOTIFICATION_TYPE_MULTIPLE)
          .SetItems(std::vector<message_center::NotificationItem>{
              {u"abc", u"123"}, {u"d<e>f", u"4&6"}})
          .GetResult(),
      nullptr);
  content::RunAllTasksUntilIdle();
}

TEST_F(NotificationPlatformBridgeLinuxTest, NotificationTimeoutsNoPersistence) {
  const int32_t kExpireTimeout = 25000;
  const int32_t kExpireTimeoutNever = 0;

  int call_count = 0;
  fake_notification_proxy_->SetNotifyCallback(base::BindLambdaForTesting(
      [&](const NotificationRequest& request) -> uint32_t {
        call_count++;
        if (call_count == 1) {
          EXPECT_EQ(kExpireTimeout, request.expire_timeout);
          return 1;
        } else {
          EXPECT_EQ(kExpireTimeoutNever, request.expire_timeout);
          return 2;
        }
      }));

  CreateNotificationBridgeLinux(TestParams());
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1").SetNeverTimeout(false).GetResult(), nullptr);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("2").SetNeverTimeout(true).GetResult(), nullptr);
  content::RunAllTasksUntilIdle();
}

TEST_F(NotificationPlatformBridgeLinuxTest,
       NeverTimeoutUrgencyFollowsGnomeShowBanners) {
  constexpr uint8_t kUrgencyNormal = 1;
  constexpr uint8_t kUrgencyCritical = 2;
  std::vector<uint8_t> urgencies;
  fake_notification_proxy_->SetNotifyCallback(base::BindLambdaForTesting(
      [&](const NotificationRequest& request) -> uint32_t {
        urgencies.push_back(request.urgency);
        return urgencies.size();
      }));

  CreateNotificationBridgeLinux(TestParams().SetServerName("gnome-shell"));
  auto display = [&](const std::string& id) {
    notification_bridge_linux_->Display(
        NotificationHandler::Type::WEB_PERSISTENT, profile(),
        NotificationBuilder(id).SetNeverTimeout(true).GetResult(), nullptr);
    content::RunAllTasksUntilIdle();
  };

  // Unknown show-banners (e.g. missing schema): keep the current behavior.
  SetGnomeShowBanners(std::nullopt);
  display("1");
  // Banners enabled: critical, so GNOME Shell doesn't auto-hide it.
  SetGnomeShowBanners(true);
  display("2");
  // Do Not Disturb: normal urgency, so GNOME Shell doesn't show a banner.
  SetGnomeShowBanners(false);
  display("3");
  EXPECT_THAT(
      urgencies,
      testing::ElementsAre(kUrgencyCritical, kUrgencyCritical, kUrgencyNormal));
}

TEST_F(NotificationPlatformBridgeLinuxTest,
       NeverTimeoutUrgencyIgnoresShowBannersOnOtherServers) {
  constexpr uint8_t kUrgencyCritical = 2;
  std::optional<uint8_t> urgency;
  fake_notification_proxy_->SetNotifyCallback(base::BindLambdaForTesting(
      [&](const NotificationRequest& request) -> uint32_t {
        urgency = request.urgency;
        return 1;
      }));

  CreateNotificationBridgeLinux(TestParams().SetServerName("cinnamon"));
  SetGnomeShowBanners(false);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1").SetNeverTimeout(true).GetResult(), nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(kUrgencyCritical, urgency);
}

TEST_F(NotificationPlatformBridgeLinuxTest,
       SystemAndHighPriorityStayCriticalWhileGnomeShowBannersDisabled) {
  constexpr uint8_t kUrgencyNormal = 1;
  constexpr uint8_t kUrgencyCritical = 2;
  std::vector<uint8_t> urgencies;
  fake_notification_proxy_->SetNotifyCallback(base::BindLambdaForTesting(
      [&](const NotificationRequest& request) -> uint32_t {
        urgencies.push_back(request.urgency);
        return urgencies.size();
      }));

  CreateNotificationBridgeLinux(TestParams().SetServerName("gnome-shell"));
  SetGnomeShowBanners(false);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1").SetSystemPriority().GetResult(), nullptr);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("2")
          .SetNeverTimeout(true)
          .SetPriority(message_center::HIGH_PRIORITY)
          .GetResult(),
      nullptr);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("3")
          .SetNeverTimeout(true)
          .SetPriority(message_center::MAX_PRIORITY)
          .GetResult(),
      nullptr);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("4").SetNeverTimeout(true).GetResult(), nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_THAT(urgencies,
              testing::ElementsAre(kUrgencyCritical, kUrgencyCritical,
                                   kUrgencyCritical, kUrgencyNormal));
}

TEST_F(NotificationPlatformBridgeLinuxTest,
       SystemPriorityMapsToCriticalOnPlasma) {
  constexpr uint8_t kUrgencyCritical = 2;
  std::optional<uint8_t> urgency;
  fake_notification_proxy_->SetNotifyCallback(base::BindLambdaForTesting(
      [&](const NotificationRequest& request) -> uint32_t {
        urgency = request.urgency;
        return 1;
      }));

  CreateNotificationBridgeLinux(TestParams().SetServerName("Plasma"));
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1").SetSystemPriority().GetResult(), nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(kUrgencyCritical, urgency);
}

#if defined(USE_GSETTINGS)
TEST_F(NotificationPlatformBridgeLinuxTest,
       WatchGnomeShowBannersFollowsGSettingsSignal) {
  ScopedGObject<GSettings> settings =
      CreateMemorySettings(kGnomeNotificationsSchema);
  if (!settings) {
    GTEST_SKIP() << kGnomeNotificationsSchema
                 << " GSettings schema is not installed.";
  }
  ASSERT_TRUE(
      g_settings_set_boolean(settings.get(), kGnomeShowBannersKey, TRUE));

  constexpr uint8_t kUrgencyNormal = 1;
  constexpr uint8_t kUrgencyCritical = 2;
  std::vector<uint8_t> urgencies;
  fake_notification_proxy_->SetNotifyCallback(base::BindLambdaForTesting(
      [&](const NotificationRequest& request) -> uint32_t {
        urgencies.push_back(request.urgency);
        return urgencies.size();
      }));

  CreateNotificationBridgeLinux(TestParams().SetServerName("gnome-shell"),
                                settings.get());
  auto display_persistent = [&](const std::string& id) {
    notification_bridge_linux_->Display(
        NotificationHandler::Type::WEB_PERSISTENT, profile(),
        NotificationBuilder(id).SetNeverTimeout(true).GetResult(), nullptr);
    content::RunAllTasksUntilIdle();
  };

  // Banners initially enabled: persistent notification is critical.
  display_persistent("1");

  // Disable banners dynamically via GSettings: persistent notification drops
  // to normal, while SetSystemPriority() stays critical without NOTREACHED().
  ASSERT_TRUE(
      g_settings_set_boolean(settings.get(), kGnomeShowBannersKey, FALSE));
  display_persistent("2");
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("3").SetSystemPriority().GetResult(), nullptr);
  content::RunAllTasksUntilIdle();

  // Re-enable banners dynamically via GSettings: persistent notification
  // returns to critical.
  ASSERT_TRUE(
      g_settings_set_boolean(settings.get(), kGnomeShowBannersKey, TRUE));
  display_persistent("4");

  EXPECT_THAT(urgencies,
              testing::ElementsAre(kUrgencyCritical, kUrgencyNormal,
                                   kUrgencyCritical, kUrgencyCritical));
}

TEST_F(NotificationPlatformBridgeLinuxTest,
       WatchGnomeShowBannersReadsInitialFalseValue) {
  ScopedGObject<GSettings> settings =
      CreateMemorySettings(kGnomeNotificationsSchema);
  if (!settings) {
    GTEST_SKIP() << kGnomeNotificationsSchema
                 << " GSettings schema is not installed.";
  }
  ASSERT_TRUE(
      g_settings_set_boolean(settings.get(), kGnomeShowBannersKey, FALSE));

  constexpr uint8_t kUrgencyNormal = 1;
  std::optional<uint8_t> urgency;
  fake_notification_proxy_->SetNotifyCallback(base::BindLambdaForTesting(
      [&](const NotificationRequest& request) -> uint32_t {
        urgency = request.urgency;
        return 1;
      }));

  CreateNotificationBridgeLinux(TestParams().SetServerName("gnome-shell"),
                                settings.get());
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1").SetNeverTimeout(true).GetResult(), nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(kUrgencyNormal, urgency);
}

TEST_F(NotificationPlatformBridgeLinuxTest,
       WatchGnomeShowBannersIgnoresSchemaMissingKey) {
  constexpr std::array kSchemasWithoutShowBanners = {
      "org.gnome.desktop.interface",
      "org.gnome.settings-daemon.plugins.xsettings",
      "org.gtk.Settings.FileChooser",
      "org.gnome.desktop.wm.preferences",
  };
  ScopedGObject<GSettings> other_settings;
  for (const char* schema_id : kSchemasWithoutShowBanners) {
    other_settings = CreateMemorySettings(schema_id);
    if (other_settings) {
      break;
    }
  }
  if (!other_settings) {
    GTEST_SKIP() << "Could not find a test schema without show-banners.";
  }

  constexpr uint8_t kUrgencyCritical = 2;
  std::optional<uint8_t> urgency;
  fake_notification_proxy_->SetNotifyCallback(base::BindLambdaForTesting(
      [&](const NotificationRequest& request) -> uint32_t {
        urgency = request.urgency;
        return 1;
      }));

  CreateNotificationBridgeLinux(TestParams().SetServerName("gnome-shell"),
                                other_settings.get());
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1").SetNeverTimeout(true).GetResult(), nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(kUrgencyCritical, urgency);
}

TEST_F(NotificationPlatformBridgeLinuxTest,
       WatchGnomeShowBannersIgnoredOnOtherServers) {
  ScopedGObject<GSettings> settings =
      CreateMemorySettings(kGnomeNotificationsSchema);
  if (!settings) {
    GTEST_SKIP() << kGnomeNotificationsSchema
                 << " GSettings schema is not installed.";
  }
  ASSERT_TRUE(
      g_settings_set_boolean(settings.get(), kGnomeShowBannersKey, FALSE));

  constexpr uint8_t kUrgencyCritical = 2;
  std::optional<uint8_t> urgency;
  fake_notification_proxy_->SetNotifyCallback(base::BindLambdaForTesting(
      [&](const NotificationRequest& request) -> uint32_t {
        urgency = request.urgency;
        return 1;
      }));

  CreateNotificationBridgeLinux(TestParams().SetServerName("cinnamon"),
                                settings.get());
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1").SetNeverTimeout(true).GetResult(), nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(kUrgencyCritical, urgency);
}

TEST_F(NotificationPlatformBridgeLinuxTest,
       CleanUpDisconnectsShowBannersSignal) {
  ScopedGObject<GSettings> settings =
      CreateMemorySettings(kGnomeNotificationsSchema);
  if (!settings) {
    GTEST_SKIP() << kGnomeNotificationsSchema
                 << " GSettings schema is not installed.";
  }
  ASSERT_TRUE(
      g_settings_set_boolean(settings.get(), kGnomeShowBannersKey, TRUE));

  CreateNotificationBridgeLinux(TestParams().SetServerName("gnome-shell"),
                                settings.get());
  CleanUpBridge();
  content::RunAllTasksUntilIdle();
  notification_bridge_linux_.reset();

  // Mutating GSettings after CleanUp() and destruction must not fire the
  // disconnected signal handler.
  ASSERT_TRUE(
      g_settings_set_boolean(settings.get(), kGnomeShowBannersKey, FALSE));
  ASSERT_TRUE(
      g_settings_set_boolean(settings.get(), kGnomeShowBannersKey, TRUE));
}
#endif  // defined(USE_GSETTINGS)

TEST_F(NotificationPlatformBridgeLinuxTest,
       NotificationTimeoutWithPersistence) {
  const int32_t kExpireTimeoutDefault = -1;
  fake_notification_proxy_->SetNotifyCallback(base::BindLambdaForTesting(
      [=](const NotificationRequest& request) -> uint32_t {
        EXPECT_EQ(kExpireTimeoutDefault, request.expire_timeout);
        return 1;
      }));

  CreateNotificationBridgeLinux(TestParams().SetCapabilities(
      std::vector<std::string>{"actions", "body", "persistence"}));
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1").GetResult(), nullptr);
  content::RunAllTasksUntilIdle();
}

TEST_F(NotificationPlatformBridgeLinuxTest, NotificationImages) {
  const int kMaxImageWidth = 200;
  const int kMaxImageHeight = 100;

  const int original_width = kMaxImageWidth * 2;
  const int original_height = kMaxImageHeight;
  const int expected_width = kMaxImageWidth;
  const int expected_height = kMaxImageHeight / 2;

  gfx::Image original_image =
      gfx::Image(gfx::test::CreateImageSkia(original_width, original_height));

  fake_notification_proxy_->SetNotifyCallback(base::BindLambdaForTesting(
      [=](const NotificationRequest& request) -> uint32_t {
        std::string file_name;
        EXPECT_TRUE(RE2::FullMatch(
            request.body, "\\<img src=\\\"file://(.+)\\\" alt=\\\".*\\\"/\\>",
            &file_name));
        std::optional<std::vector<uint8_t>> file_contents =
            base::ReadFileToBytes(base::FilePath(file_name));
        if (!file_contents) {
          ADD_FAILURE() << "Failed to read file: " << file_name;
          return 1;
        }
        gfx::Image image = gfx::Image::CreateFrom1xPNGBytes(*file_contents);
        EXPECT_EQ(expected_width, image.Width());
        EXPECT_EQ(expected_height, image.Height());
        return 1;
      }));

  CreateNotificationBridgeLinux(TestParams());
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("")
          .SetType(message_center::NOTIFICATION_TYPE_IMAGE)
          .SetImage(original_image)
          .GetResult(),
      nullptr);
  content::RunAllTasksUntilIdle();
}

TEST_F(NotificationPlatformBridgeLinuxTest, NotificationAttribution) {
  fake_notification_proxy_->SetNotifyCallback(base::BindLambdaForTesting(
      [](const NotificationRequest& request) -> uint32_t {
        EXPECT_EQ("google.com\n\nBody text", request.body);
        EXPECT_TRUE(request.kde_origin_name.empty());
        return 1;
      }));

  CreateNotificationBridgeLinux(TestParams());
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("")
          .SetMessage(u"Body text")
          .SetOriginUrl(GURL("https://google.com/search?q=test&ie=UTF8"))
          .GetResult(),
      nullptr);
  content::RunAllTasksUntilIdle();
}

TEST_F(NotificationPlatformBridgeLinuxTest, NotificationAttributionKde) {
  fake_notification_proxy_->SetNotifyCallback(base::BindLambdaForTesting(
      [](const NotificationRequest& request) -> uint32_t {
        EXPECT_EQ("Body text", request.body);
        EXPECT_EQ("google.com", request.kde_origin_name);
        return 1;
      }));

  CreateNotificationBridgeLinux(TestParams().SetCapabilities(
      std::vector<std::string>{"actions", "body", "x-kde-origin-name"}));
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("")
          .SetMessage(u"Body text")
          .SetOriginUrl(GURL("https://google.com/search?q=test&ie=UTF8"))
          .GetResult(),
      nullptr);
  content::RunAllTasksUntilIdle();
}

TEST_F(NotificationPlatformBridgeLinuxTest, MissingActionsCapability) {
  CreateNotificationBridgeLinux(
      TestParams()
          .SetCapabilities(std::vector<std::string>{"body"})
          .SetExpectInitSuccess(false)
          .SetConnectSignals(false));
}

TEST_F(NotificationPlatformBridgeLinuxTest, MissingBodyCapability) {
  CreateNotificationBridgeLinux(
      TestParams()
          .SetCapabilities(std::vector<std::string>{"actions"})
          .SetExpectInitSuccess(false)
          .SetConnectSignals(false));
}

// A notification server that starts after the browser, e.g. when the browser
// is autostarted before the desktop's notification daemon, is used once its
// name gets an owner.
TEST_F(NotificationPlatformBridgeLinuxTest, ServerStartsAfterInitFailure) {
  dbus::Bus::ServiceOwnerChangeCallback owner_changed;
  EXPECT_CALL(*mock_bus_.get(), ListenForServiceOwnerChange(
                                    kFreedesktopNotificationsName, testing::_))
      .WillOnce(testing::SaveArg<1>(&owner_changed));
  CreateNotificationBridgeLinux(TestParams()
                                    .SetFdoNameHasOwner(false)
                                    .SetPortalNameHasOwner(false)
                                    .SetExpectInitSuccess(false));
  ASSERT_FALSE(owner_changed.is_null());

  base::MockCallback<base::RepeatingClosure> available;
  auto subscription =
      notification_bridge_linux_->AddAvailableCallback(available.Get());
  EXPECT_CALL(available, Run());
  fake_dbus_proxy_->SetFdoNameHasOwner(true);
  owner_changed.Run(":1.42");
  content::RunAllTasksUntilIdle();

  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("").GetResult(), nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(1, fake_notification_proxy_->notify_calls());
}

// Waiting for a server stops when the browser terminates.
TEST_F(NotificationPlatformBridgeLinuxTest, StopWatchingOnAppTerminating) {
  dbus::Bus::ServiceOwnerChangeCallback owner_changed;
  EXPECT_CALL(*mock_bus_.get(), ListenForServiceOwnerChange(
                                    kFreedesktopNotificationsName, testing::_))
      .WillOnce(testing::SaveArg<1>(&owner_changed));
  CreateNotificationBridgeLinux(TestParams()
                                    .SetFdoNameHasOwner(false)
                                    .SetPortalNameHasOwner(false)
                                    .SetExpectInitSuccess(false));
  ASSERT_FALSE(owner_changed.is_null());

  EXPECT_CALL(*mock_bus_.get(),
              UnlistenForServiceOwnerChange(kFreedesktopNotificationsName,
                                            testing::Eq(owner_changed)));
  // This can only run once per process.
  browser_shutdown::NotifyAppTerminating();
  testing::Mock::VerifyAndClearExpectations(mock_bus_.get());
}

TEST_F(NotificationPlatformBridgeLinuxTest, EscapeHtml) {
  fake_notification_proxy_->SetNotifyCallback(base::BindLambdaForTesting(
      [](const NotificationRequest& request) -> uint32_t {
        EXPECT_EQ("&lt;span id='1' class=\"2\"&gt;&amp;#39;&lt;/span&gt;",
                  request.body);
        return 1;
      }));

  CreateNotificationBridgeLinux(TestParams());
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("")
          .SetMessage(u"<span id='1' class=\"2\">&#39;</span>")
          .GetResult(),
      nullptr);
  content::RunAllTasksUntilIdle();
}

TEST_F(NotificationPlatformBridgeLinuxTest, Silent) {
  int call_count = 0;
  fake_notification_proxy_->SetNotifyCallback(base::BindLambdaForTesting(
      [&](const NotificationRequest& request) -> uint32_t {
        call_count++;
        if (call_count == 1) {
          EXPECT_FALSE(request.silent);
          return 1;
        } else {
          EXPECT_TRUE(request.silent);
          return 2;
        }
      }));

  CreateNotificationBridgeLinux(TestParams());
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1").SetSilent(false).GetResult(), nullptr);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("2").SetSilent(true).GetResult(), nullptr);
  content::RunAllTasksUntilIdle();
}

TEST_F(NotificationPlatformBridgeLinuxTest, OriginUrlFormat) {
  int call_count = 0;
  fake_notification_proxy_->SetNotifyCallback(base::BindLambdaForTesting(
      [&](const NotificationRequest& request) -> uint32_t {
        call_count++;
        switch (call_count) {
          case 1:
            EXPECT_EQ("google.com", request.body);
            break;
          case 2:
            EXPECT_EQ("mail.google.com", request.body);
            break;
          case 3:
            EXPECT_EQ("123.123.123.123", request.body);
            break;
          case 4:
            EXPECT_EQ("a.b.c.co.uk", request.body);
            break;
          case 5:
            EXPECT_EQ("evilsite.com", request.body);
            break;
        }
        return call_count;
      }));

  CreateNotificationBridgeLinux(TestParams().SetCapabilities(
      std::vector<std::string>{"actions", "body"}));
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1")
          .SetOriginUrl(GURL("https://google.com"))
          .GetResult(),
      nullptr);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("2")
          .SetOriginUrl(GURL("https://mail.google.com"))
          .GetResult(),
      nullptr);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("3")
          .SetOriginUrl(GURL("https://123.123.123.123"))
          .GetResult(),
      nullptr);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("4")
          .SetOriginUrl(GURL("https://a.b.c.co.uk/file.html"))
          .GetResult(),
      nullptr);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("5")
          .SetOriginUrl(GURL(
              "https://google.com.blahblahblahblahblahblahblah.evilsite.com"))
          .GetResult(),
      nullptr);
  content::RunAllTasksUntilIdle();
}

TEST_F(NotificationPlatformBridgeLinuxTest,
       OldCinnamonNotificationsHaveClosebutton) {
  fake_notification_proxy_->SetNotifyCallback(base::BindLambdaForTesting(
      [](const NotificationRequest& request) -> uint32_t {
        if (request.actions.size() == 3) {
          EXPECT_EQ("default", request.actions[0].id);
          EXPECT_EQ("Activate", request.actions[0].label);
          EXPECT_EQ("settings", request.actions[1].id);
          EXPECT_EQ("Settings", request.actions[1].label);
          EXPECT_EQ("close", request.actions[2].id);
          EXPECT_EQ("Close", request.actions[2].label);
        } else {
          ADD_FAILURE() << "Expected 3 actions, got " << request.actions.size();
        }
        return 1;
      }));

  CreateNotificationBridgeLinux(
      TestParams().SetServerName("cinnamon").SetServerVersion("3.6.7"));
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("").GetResult(), nullptr);
  content::RunAllTasksUntilIdle();
}

TEST_F(NotificationPlatformBridgeLinuxTest,
       NewCinnamonNotificationsDontHaveClosebutton) {
  fake_notification_proxy_->SetNotifyCallback(base::BindLambdaForTesting(
      [](const NotificationRequest& request) -> uint32_t {
        if (request.actions.size() == 2) {
          EXPECT_EQ("default", request.actions[0].id);
          EXPECT_EQ("Activate", request.actions[0].label);
          EXPECT_EQ("settings", request.actions[1].id);
          EXPECT_EQ("Settings", request.actions[1].label);
        } else {
          ADD_FAILURE() << "Expected 2 actions, got " << request.actions.size();
        }
        return 1;
      }));

  CreateNotificationBridgeLinux(
      TestParams().SetServerName("cinnamon").SetServerVersion("3.8.0"));
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("").GetResult(), nullptr);
  content::RunAllTasksUntilIdle();
}

TEST_F(NotificationPlatformBridgeLinuxTest, IconUsesAppIconAndImagePath) {
  fake_notification_proxy_->SetNotifyCallback(base::BindLambdaForTesting(
      [](const NotificationRequest& request) -> uint32_t {
        EXPECT_TRUE(base::EndsWith(request.app_icon, "/logo.png"));
        EXPECT_TRUE(base::EndsWith(request.image_path, "/icon.png"));
        return 1;
      }));

  CreateNotificationBridgeLinux(TestParams());
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("")
          .SetIcon(gfx::test::CreateImage(192, 192))
          .GetResult(),
      nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(1, fake_notification_proxy_->notify_calls());
}

TEST_F(NotificationPlatformBridgeLinuxTest, CinnamonIconOmitsAppIcon) {
  fake_notification_proxy_->SetNotifyCallback(base::BindLambdaForTesting(
      [](const NotificationRequest& request) -> uint32_t {
        // Cinnamon would show `image-path` as a large body image if
        // `app_icon` were also set.
        EXPECT_EQ("", request.app_icon);
        EXPECT_TRUE(base::EndsWith(request.image_path, "/icon.png"));
        return 1;
      }));

  CreateNotificationBridgeLinux(
      TestParams().SetServerName("cinnamon").SetServerVersion("6.6.0"));
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("")
          .SetIcon(gfx::test::CreateImage(192, 192))
          .GetResult(),
      nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(1, fake_notification_proxy_->notify_calls());
}

TEST_F(NotificationPlatformBridgeLinuxTest, CinnamonWithoutIconUsesAppIcon) {
  fake_notification_proxy_->SetNotifyCallback(base::BindLambdaForTesting(
      [](const NotificationRequest& request) -> uint32_t {
        EXPECT_TRUE(base::EndsWith(request.app_icon, "/logo.png"));
        EXPECT_EQ("", request.image_path);
        return 1;
      }));

  CreateNotificationBridgeLinux(
      TestParams().SetServerName("cinnamon").SetServerVersion("6.6.0"));
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("").GetResult(), nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(1, fake_notification_proxy_->notify_calls());
}

TEST_F(NotificationPlatformBridgeLinuxTest, NoSettingsButton) {
  fake_notification_proxy_->SetNotifyCallback(base::BindLambdaForTesting(
      [](const NotificationRequest& request) -> uint32_t {
        if (request.actions.size() == 1) {
          EXPECT_EQ("default", request.actions[0].id);
          EXPECT_EQ("Activate", request.actions[0].label);
        } else {
          ADD_FAILURE() << "Expected 1 action, got " << request.actions.size();
        }
        return 1;
      }));

  CreateNotificationBridgeLinux(
      TestParams().SetServerName("cinnamon").SetServerVersion("3.8.0"));
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("")
          .SetSettingsButtonHandler(SettingsButtonHandler::NONE)
          .GetResult(),
      nullptr);
  content::RunAllTasksUntilIdle();
}

TEST_F(NotificationPlatformBridgeLinuxTest, ActivationToken) {
  static constexpr char kToken[] = "test-token";
  CreateNotificationBridgeLinux(TestParams());
  SendActivationToken(1, kToken);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(base::nix::TakeXdgActivationToken(), kToken);
}

TEST_F(NotificationPlatformBridgeLinuxTest, DefaultButtonForwards) {
  fake_notification_proxy_->SetNotificationId(1);

  CreateNotificationBridgeLinux(TestParams());
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1")
          .SetOriginUrl(GURL("https://google.com"))
          .GetResult(),
      nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(1, fake_notification_proxy_->notify_calls());

  InvokeAction(1, "default");

  EXPECT_EQ(NotificationOperation::kClick, last_operation_);
  EXPECT_EQ(false, last_action_index_.has_value());
}

TEST_F(NotificationPlatformBridgeLinuxTest, SettingsButtonForwards) {
  fake_notification_proxy_->SetNotificationId(1);

  CreateNotificationBridgeLinux(TestParams());
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1")
          .SetOriginUrl(GURL("https://google.com"))
          .GetResult(),
      nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(1, fake_notification_proxy_->notify_calls());

  InvokeAction(1, "settings");

  EXPECT_EQ(NotificationOperation::kSettings, last_operation_);
}

TEST_F(NotificationPlatformBridgeLinuxTest, ActionButtonForwards) {
  fake_notification_proxy_->SetNotificationId(1);

  CreateNotificationBridgeLinux(TestParams());
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1")
          .SetOriginUrl(GURL("https://google.com"))
          .AddButton(ButtonInfo(u"button0"))
          .AddButton(ButtonInfo(u"button1"))
          .GetResult(),
      nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(1, fake_notification_proxy_->notify_calls());

  InvokeAction(1, "1");

  EXPECT_EQ(NotificationOperation::kClick, last_operation_);
  EXPECT_EQ(1, last_action_index_);
}

TEST_F(NotificationPlatformBridgeLinuxTest, CloseButtonForwards) {
  fake_notification_proxy_->SetNotificationId(1);

  // The custom close button is only auto-added on older Cinnamon.
  CreateNotificationBridgeLinux(TestParams().SetServerName("cinnamon"));
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1")
          .SetOriginUrl(GURL("https://google.com"))
          .GetResult(),
      nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(1, fake_notification_proxy_->notify_calls());

  InvokeAction(1, "close");

  EXPECT_EQ(NotificationOperation::kClose, last_operation_);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(1, fake_notification_proxy_->close_calls());
  EXPECT_EQ(1u, fake_notification_proxy_->last_closed_id());
}

TEST_F(NotificationPlatformBridgeLinuxTest,
       CloseButtonWithSynchronousCloseInHandler) {
  display_service_tester_->SetProcessNotificationOperationDelegate(
      base::BindLambdaForTesting(
          [&](NotificationOperation operation,
              NotificationHandler::Type notification_type, const GURL& origin,
              const std::string& notification_id,
              const std::optional<int>& action_index,
              const std::optional<std::u16string>& reply,
              const std::optional<bool>& by_user,
              const std::optional<bool>& is_suspicious) {
            HandleOperation(operation, notification_type, origin,
                            notification_id, action_index, reply, by_user,
                            is_suspicious);
            if (operation == NotificationOperation::kClose) {
              notification_bridge_linux_->Close(profile(), notification_id);
            }
          }));

  CreateNotificationBridgeLinux(TestParams().SetServerName("cinnamon"));

  fake_notification_proxy_->SetNotificationId(1);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::NOTIFICATIONS_MUTED, profile(),
      NotificationBuilder("1")
          .SetOriginUrl(GURL("https://google.com"))
          .GetResult(),
      nullptr);
  content::RunAllTasksUntilIdle();

  fake_notification_proxy_->SetNotificationId(2);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("2")
          .SetOriginUrl(GURL("https://google.com"))
          .GetResult(),
      nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(2, fake_notification_proxy_->notify_calls());

  InvokeAction(1, "close");

  EXPECT_EQ(NotificationOperation::kClose, last_operation_);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(1, fake_notification_proxy_->close_calls());
  EXPECT_EQ(1u, fake_notification_proxy_->last_closed_id());

  std::set<std::string> displayed;
  notification_bridge_linux_->GetDisplayed(
      profile(), base::BindLambdaForTesting(
                     [&](std::set<std::string> set, bool supports_sync) {
                       displayed = std::move(set);
                     }));
  EXPECT_THAT(displayed, testing::UnorderedElementsAre("2"));
}

TEST_F(NotificationPlatformBridgeLinuxTest, NotificationRepliedForwards) {
  fake_notification_proxy_->SetNotificationId(1);

  CreateNotificationBridgeLinux(TestParams().SetCapabilities(
      std::vector<std::string>{"actions", "body", "inline-reply"}));

  ButtonInfo replyButton(u"button0");
  replyButton.placeholder = u"Reply...";

  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1").AddButton(replyButton).GetResult(), nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(1, fake_notification_proxy_->notify_calls());

  ReplyToNotification(1, "Hello");

  EXPECT_EQ(NotificationOperation::kClick, last_operation_);
  EXPECT_FALSE(last_action_index_.has_value());
  EXPECT_EQ(u"Hello", last_reply_);
}

TEST_F(NotificationPlatformBridgeLinuxTest, NotificationClosedForwards) {
  fake_notification_proxy_->SetNotificationId(1);

  CreateNotificationBridgeLinux(TestParams());
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1").GetResult(), nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(1, fake_notification_proxy_->notify_calls());

  NotificationClosed(1, 3 /* closed by user */);

  EXPECT_EQ(NotificationOperation::kClose, last_operation_);
}

TEST_F(NotificationPlatformBridgeLinuxTest,
       NotificationClosedWithSynchronousCloseInHandler) {
  display_service_tester_->SetProcessNotificationOperationDelegate(
      base::BindLambdaForTesting(
          [&](NotificationOperation operation,
              NotificationHandler::Type notification_type, const GURL& origin,
              const std::string& notification_id,
              const std::optional<int>& action_index,
              const std::optional<std::u16string>& reply,
              const std::optional<bool>& by_user,
              const std::optional<bool>& is_suspicious) {
            HandleOperation(operation, notification_type, origin,
                            notification_id, action_index, reply, by_user,
                            is_suspicious);
            if (operation == NotificationOperation::kClose) {
              notification_bridge_linux_->Close(profile(), notification_id);
            }
          }));

  CreateNotificationBridgeLinux(TestParams());

  fake_notification_proxy_->SetNotificationId(1);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::NOTIFICATIONS_MUTED, profile(),
      NotificationBuilder("1").GetResult(), nullptr);
  content::RunAllTasksUntilIdle();

  fake_notification_proxy_->SetNotificationId(2);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("2").GetResult(), nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(2, fake_notification_proxy_->notify_calls());

  NotificationClosed(1, 3 /* closed by user */);

  EXPECT_EQ(NotificationOperation::kClose, last_operation_);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(0, fake_notification_proxy_->close_calls());

  std::set<std::string> displayed;
  notification_bridge_linux_->GetDisplayed(
      profile(), base::BindLambdaForTesting(
                     [&](std::set<std::string> set, bool supports_sync) {
                       displayed = std::move(set);
                     }));
  EXPECT_THAT(displayed, testing::UnorderedElementsAre("2"));
}

TEST_F(NotificationPlatformBridgeLinuxTest,
       PortalCloseButtonWithSynchronousCloseInHandler) {
  display_service_tester_->SetProcessNotificationOperationDelegate(
      base::BindLambdaForTesting(
          [&](NotificationOperation operation,
              NotificationHandler::Type notification_type, const GURL& origin,
              const std::string& notification_id,
              const std::optional<int>& action_index,
              const std::optional<std::u16string>& reply,
              const std::optional<bool>& by_user,
              const std::optional<bool>& is_suspicious) {
            HandleOperation(operation, notification_type, origin,
                            notification_id, action_index, reply, by_user,
                            is_suspicious);
            if (operation == NotificationOperation::kClose) {
              notification_bridge_linux_->Close(profile(), notification_id);
            }
          }));

  std::vector<std::string> portal_ids;
  fake_portal_notification_proxy_->SetAddNotificationCallback(
      base::BindLambdaForTesting([&](const PortalNotificationRequest& request) {
        portal_ids.push_back(request.id);
      }));

  CreateNotificationBridgeLinux(
      TestParams().SetFdoNameHasOwner(false).SetPortalNameHasOwner(true));

  notification_bridge_linux_->Display(
      NotificationHandler::Type::NOTIFICATIONS_MUTED, profile(),
      NotificationBuilder("1").GetResult(), nullptr);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("2").GetResult(), nullptr);
  content::RunAllTasksUntilIdle();
  ASSERT_EQ(2u, portal_ids.size());

  fake_portal_notification_proxy_->FireActionInvoked(portal_ids[0], "close");

  EXPECT_EQ(NotificationOperation::kClose, last_operation_);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(1, fake_portal_notification_proxy_->remove_notification_calls());
  EXPECT_EQ(portal_ids[0], fake_portal_notification_proxy_->last_removed_id());

  std::set<std::string> displayed;
  notification_bridge_linux_->GetDisplayed(
      profile(), base::BindLambdaForTesting(
                     [&](std::set<std::string> set, bool supports_sync) {
                       displayed = std::move(set);
                     }));
  EXPECT_THAT(displayed, testing::UnorderedElementsAre("2"));
}

TEST_F(NotificationPlatformBridgeLinuxTest, PortalFallbackWhenFdoUnavailable) {
  std::string captured_portal_id;
  fake_portal_notification_proxy_->SetAddNotificationCallback(
      base::BindLambdaForTesting([&](const PortalNotificationRequest& request) {
        EXPECT_EQ("The Title", request.title);
        EXPECT_EQ("Body text", request.body);
        EXPECT_EQ("normal", request.priority);
        captured_portal_id = request.id;
      }));

  CreateNotificationBridgeLinux(
      TestParams().SetFdoNameHasOwner(false).SetPortalNameHasOwner(true));

  notification_bridge_linux_->Display(NotificationHandler::Type::WEB_PERSISTENT,
                                      profile(),
                                      NotificationBuilder("1")
                                          .SetTitle(u"The Title")
                                          .SetMessage(u"Body text")
                                          .GetResult(),
                                      nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(1, fake_portal_notification_proxy_->add_notification_calls());
  EXPECT_EQ(0, fake_notification_proxy_->notify_calls());

  notification_bridge_linux_->Close(profile(), "1");
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(1, fake_portal_notification_proxy_->remove_notification_calls());
  EXPECT_EQ(captured_portal_id,
            fake_portal_notification_proxy_->last_removed_id());
}

TEST_F(NotificationPlatformBridgeLinuxTest,
       PortalFallbackWhenFdoMissingCapabilities) {
  CreateNotificationBridgeLinux(
      TestParams()
          .SetFdoNameHasOwner(true)
          .SetPortalNameHasOwner(true)
          .SetCapabilities(std::vector<std::string>{}));

  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1").SetTitle(u"Title").GetResult(), nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(1, fake_portal_notification_proxy_->add_notification_calls());
  EXPECT_EQ(0, fake_notification_proxy_->notify_calls());
}

TEST_F(NotificationPlatformBridgeLinuxTest, PortalV1Fallback) {
  fake_portal_notification_proxy_->SetPortalVersion(1);

  bool add_notification_called = false;
  fake_portal_notification_proxy_->SetAddNotificationCallback(
      base::BindLambdaForTesting([&](const PortalNotificationRequest& request) {
        add_notification_called = true;
        EXPECT_TRUE(request.markup_body.empty());
        EXPECT_TRUE(request.category.empty());
        EXPECT_TRUE(request.sound.empty());
        EXPECT_TRUE(request.display_hints.empty());
        EXPECT_FALSE(request.icon_bytes.empty());
        EXPECT_FALSE(request.icon_has_fd);
        for (const auto& button : request.buttons) {
          EXPECT_TRUE(button.purpose.empty());
        }
      }));

  ButtonInfo reply_button(u"Reply");
  reply_button.placeholder = u"Placeholder";
  gfx::Image icon = gfx::test::CreateImage(16, 16);

  CreateNotificationBridgeLinux(
      TestParams().SetFdoNameHasOwner(false).SetPortalNameHasOwner(true));

  notification_bridge_linux_->Display(NotificationHandler::Type::WEB_PERSISTENT,
                                      profile(),
                                      NotificationBuilder("1")
                                          .SetTitle(u"Title")
                                          .SetMessage(u"Message")
                                          .SetSilent(true)
                                          .SetIcon(icon)
                                          .AddButton(reply_button)
                                          .GetResult(),
                                      nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_TRUE(add_notification_called);
}

// Regression test for https://crbug.com/573427860: a themed vector icon must be
// rasterized with a ColorProvider instead of crashing.
TEST_F(NotificationPlatformBridgeLinuxTest, VectorIconWithColorId) {
  constexpr int kIconSize = 32;
  fake_portal_notification_proxy_->SetPortalVersion(1);

  bool add_notification_called = false;
  fake_portal_notification_proxy_->SetAddNotificationCallback(
      base::BindLambdaForTesting([&](const PortalNotificationRequest& request) {
        add_notification_called = true;
        ASSERT_FALSE(request.icon_bytes.empty());
        gfx::Image image = gfx::Image::CreateFrom1xPNGBytes(request.icon_bytes);
        EXPECT_EQ(kIconSize, image.Width());
        EXPECT_EQ(kIconSize, image.Height());
      }));

  CreateNotificationBridgeLinux(
      TestParams().SetFdoNameHasOwner(false).SetPortalNameHasOwner(true));

  Notification notification = NotificationBuilder("1").GetResult();
  notification.set_icon(ui::ImageModel::FromVectorIcon(
      vector_icons::kSettingsIcon, ui::kColorAccent, kIconSize));
  notification_bridge_linux_->Display(NotificationHandler::Type::WEB_PERSISTENT,
                                      profile(), notification,
                                      /*metadata=*/nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_TRUE(add_notification_called);
}

TEST_F(NotificationPlatformBridgeLinuxTest, PortalSilentAndV2Keys) {
  fake_portal_notification_proxy_->SetPortalVersion(2);

  bool add_notification_called = false;
  fake_portal_notification_proxy_->SetAddNotificationCallback(
      base::BindLambdaForTesting([&](const PortalNotificationRequest& request) {
        add_notification_called = true;
        EXPECT_EQ("silent", request.sound);
        EXPECT_EQ("browser.web-notification", request.category);
        EXPECT_TRUE(request.icon_has_fd);
        EXPECT_FALSE(request.buttons.empty());
        EXPECT_EQ("im.reply-with-text", request.buttons[0].purpose);
      }));

  ButtonInfo reply_button(u"Reply");
  reply_button.placeholder = u"Placeholder";
  gfx::Image icon = gfx::test::CreateImage(16, 16);

  CreateNotificationBridgeLinux(
      TestParams().SetFdoNameHasOwner(false).SetPortalNameHasOwner(true));

  notification_bridge_linux_->Display(NotificationHandler::Type::WEB_PERSISTENT,
                                      profile(),
                                      NotificationBuilder("1")
                                          .SetTitle(u"Title")
                                          .SetMessage(u"Message")
                                          .SetSilent(true)
                                          .SetIcon(icon)
                                          .AddButton(reply_button)
                                          .GetResult(),
                                      nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_TRUE(add_notification_called);
}

TEST_F(NotificationPlatformBridgeLinuxTest, PortalActionInvoked) {
  std::string captured_portal_id;
  fake_portal_notification_proxy_->SetAddNotificationCallback(
      base::BindLambdaForTesting([&](const PortalNotificationRequest& request) {
        captured_portal_id = request.id;
      }));

  CreateNotificationBridgeLinux(
      TestParams().SetFdoNameHasOwner(false).SetPortalNameHasOwner(true));

  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1").GetResult(), nullptr);
  content::RunAllTasksUntilIdle();

  fake_portal_notification_proxy_->FireActionInvoked(captured_portal_id,
                                                     "default");
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(NotificationOperation::kClick, last_operation_);
  EXPECT_FALSE(last_action_index_.has_value());
}

TEST_F(NotificationPlatformBridgeLinuxTest,
       PortalActionInvokedWithTargetAndPlatformData) {
  std::string captured_portal_id;
  fake_portal_notification_proxy_->SetAddNotificationCallback(
      base::BindLambdaForTesting([&](const PortalNotificationRequest& request) {
        captured_portal_id = request.id;
      }));

  CreateNotificationBridgeLinux(
      TestParams().SetFdoNameHasOwner(false).SetPortalNameHasOwner(true));

  ButtonInfo button0(u"Reply");
  button0.placeholder = u"Placeholder";
  ButtonInfo button1(u"Normal Button");

  notification_bridge_linux_->Display(NotificationHandler::Type::WEB_PERSISTENT,
                                      profile(),
                                      NotificationBuilder("1")
                                          .AddButton(button0)
                                          .AddButton(button1)
                                          .GetResult(),
                                      nullptr);
  content::RunAllTasksUntilIdle();

  // Fire action "1" (normal button) with target param and reply_text present.
  // reply_text should be ignored because button 1 is not the inline reply.
  fake_portal_notification_proxy_->FireActionInvoked(
      captured_portal_id, "1", /*activation_token=*/"token123",
      /*reply_text=*/"ignored reply", /*include_target_param=*/true);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(NotificationOperation::kClick, last_operation_);
  EXPECT_EQ(1, last_action_index_);
  EXPECT_FALSE(last_reply_.has_value());

  // Fire action "0" (inline reply button) with target param and reply_text.
  fake_portal_notification_proxy_->FireActionInvoked(
      captured_portal_id, "0", /*activation_token=*/"token123",
      /*reply_text=*/"valid reply", /*include_target_param=*/true);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(NotificationOperation::kClick, last_operation_);
  EXPECT_EQ(0, last_action_index_);
  EXPECT_EQ(u"valid reply", last_reply_);
}

TEST_F(NotificationPlatformBridgeLinuxTest, PortalActionButtonInvoked) {
  std::string captured_portal_id;
  fake_portal_notification_proxy_->SetAddNotificationCallback(
      base::BindLambdaForTesting([&](const PortalNotificationRequest& request) {
        captured_portal_id = request.id;
      }));

  CreateNotificationBridgeLinux(
      TestParams().SetFdoNameHasOwner(false).SetPortalNameHasOwner(true));

  notification_bridge_linux_->Display(NotificationHandler::Type::WEB_PERSISTENT,
                                      profile(),
                                      NotificationBuilder("1")
                                          .AddButton(ButtonInfo(u"Button 0"))
                                          .AddButton(ButtonInfo(u"Button 1"))
                                          .GetResult(),
                                      nullptr);
  content::RunAllTasksUntilIdle();

  fake_portal_notification_proxy_->FireActionInvoked(captured_portal_id, "1");
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(NotificationOperation::kClick, last_operation_);
  EXPECT_EQ(1, last_action_index_);
}

TEST_F(NotificationPlatformBridgeLinuxTest, PortalInlineReplyInvoked) {
  std::string captured_portal_id;
  fake_portal_notification_proxy_->SetAddNotificationCallback(
      base::BindLambdaForTesting([&](const PortalNotificationRequest& request) {
        captured_portal_id = request.id;
      }));

  CreateNotificationBridgeLinux(
      TestParams().SetFdoNameHasOwner(false).SetPortalNameHasOwner(true));

  ButtonInfo button(u"Reply");
  button.placeholder = u"Type a message...";
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1").AddButton(button).GetResult(), nullptr);
  content::RunAllTasksUntilIdle();

  fake_portal_notification_proxy_->FireActionInvoked(captured_portal_id, "0",
                                                     /*activation_token=*/"",
                                                     /*reply_text=*/"my reply");
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(NotificationOperation::kClick, last_operation_);
  EXPECT_EQ(0, last_action_index_);
  EXPECT_EQ(u"my reply", last_reply_);
}

TEST_F(NotificationPlatformBridgeLinuxTest,
       PortalSingleInlineReplyRestriction) {
  bool add_notification_called = false;
  fake_portal_notification_proxy_->SetAddNotificationCallback(
      base::BindLambdaForTesting([&](const PortalNotificationRequest& request) {
        add_notification_called = true;
        ASSERT_EQ(2u, request.buttons.size());
        EXPECT_EQ("im.reply-with-text", request.buttons[0].purpose);
        EXPECT_TRUE(request.buttons[1].purpose.empty());
      }));

  CreateNotificationBridgeLinux(
      TestParams().SetFdoNameHasOwner(false).SetPortalNameHasOwner(true));

  ButtonInfo button0(u"Reply 0");
  button0.placeholder = u"Placeholder 0";
  ButtonInfo button1(u"Reply 1");
  button1.placeholder = u"Placeholder 1";

  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1")
          .SetSettingsButtonHandler(message_center::SettingsButtonHandler::NONE)
          .AddButton(button0)
          .AddButton(button1)
          .GetResult(),
      nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_TRUE(add_notification_called);
}

TEST_F(NotificationPlatformBridgeLinuxTest,
       PortalMultipleButtonsAndInlineReplyIndex) {
  std::string captured_portal_id;
  fake_portal_notification_proxy_->SetAddNotificationCallback(
      base::BindLambdaForTesting([&](const PortalNotificationRequest& request) {
        captured_portal_id = request.id;
        ASSERT_EQ(2u, request.buttons.size());
        EXPECT_EQ("0", request.buttons[0].action);
        EXPECT_EQ("im.reply-with-text", request.buttons[0].purpose);
        EXPECT_EQ("1", request.buttons[1].action);
        EXPECT_TRUE(request.buttons[1].purpose.empty());
      }));

  CreateNotificationBridgeLinux(
      TestParams().SetFdoNameHasOwner(false).SetPortalNameHasOwner(true));

  ButtonInfo button0(u"Reply");
  button0.placeholder = u"Type a message...";
  ButtonInfo button1(u"Normal Button");

  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1")
          .SetSettingsButtonHandler(message_center::SettingsButtonHandler::NONE)
          .AddButton(button0)
          .AddButton(button1)
          .GetResult(),
      nullptr);
  content::RunAllTasksUntilIdle();

  // Activate Button 1 (Normal Button).
  fake_portal_notification_proxy_->FireActionInvoked(captured_portal_id, "1");
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(NotificationOperation::kClick, last_operation_);
  EXPECT_EQ(1, last_action_index_);
}

TEST_F(NotificationPlatformBridgeLinuxTest, PortalGetDisplayedNotSynchronized) {
  CreateNotificationBridgeLinux(
      TestParams().SetFdoNameHasOwner(false).SetPortalNameHasOwner(true));

  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1").GetResult(), nullptr);
  content::RunAllTasksUntilIdle();

  std::set<std::string> displayed;
  bool supports_synchronization = true;
  notification_bridge_linux_->GetDisplayed(
      profile(), base::BindLambdaForTesting(
                     [&](std::set<std::string> set, bool supports_sub) {
                       displayed = std::move(set);
                       supports_synchronization = supports_sub;
                     }));
  content::RunAllTasksUntilIdle();
  EXPECT_FALSE(supports_synchronization);
  EXPECT_THAT(displayed, testing::UnorderedElementsAre("1"));
}

TEST_F(NotificationPlatformBridgeLinuxTest,
       PortalIdDisambiguatesProfileAndNotificationId) {
  std::vector<std::string> portal_ids;
  fake_portal_notification_proxy_->SetAddNotificationCallback(
      base::BindLambdaForTesting([&](const PortalNotificationRequest& request) {
        portal_ids.push_back(request.id);
      }));

  CreateNotificationBridgeLinux(
      TestParams().SetFdoNameHasOwner(false).SetPortalNameHasOwner(true));

  // Two different notifications with potentially colliding characters.
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("a:b").GetResult(), nullptr);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("b").GetResult(), nullptr);
  content::RunAllTasksUntilIdle();

  ASSERT_EQ(2u, portal_ids.size());
  EXPECT_NE(portal_ids[0], portal_ids[1]);
}

TEST_F(NotificationPlatformBridgeLinuxTest, PortalServiceActivation) {
  CreateNotificationBridgeLinux(TestParams()
                                    .SetFdoNameHasOwner(false)
                                    .SetPortalNameHasOwner(false)
                                    .SetPortalActivatable(true));

  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1").SetTitle(u"Title").GetResult(), nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(1, fake_portal_notification_proxy_->add_notification_calls());
}

TEST_F(NotificationPlatformBridgeLinuxTest, PortalSignalConnectionFailure) {
  CreateNotificationBridgeLinux(TestParams()
                                    .SetFdoNameHasOwner(false)
                                    .SetPortalNameHasOwner(true)
                                    .SetConnectSignals(false)
                                    .SetExpectInitSuccess(false));

  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1").GetResult(), nullptr);
  content::RunAllTasksUntilIdle();

  // AddNotification should not be called if signal connection failed.
  EXPECT_EQ(0, fake_portal_notification_proxy_->add_notification_calls());
}

TEST_F(NotificationPlatformBridgeLinuxTest, PortalVersionReadFailure) {
  fake_portal_notification_proxy_->SetVersionReadShouldFail(true);

  CreateNotificationBridgeLinux(TestParams()
                                    .SetFdoNameHasOwner(false)
                                    .SetPortalNameHasOwner(true)
                                    .SetExpectInitSuccess(false));

  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1").GetResult(), nullptr);
  content::RunAllTasksUntilIdle();

  // AddNotification should not be called if version read failed.
  EXPECT_EQ(0, fake_portal_notification_proxy_->add_notification_calls());
}

TEST_F(NotificationPlatformBridgeLinuxTest, PortalNotificationAttribution) {
  fake_portal_notification_proxy_->SetPortalVersion(2);

  bool add_notification_called = false;
  fake_portal_notification_proxy_->SetAddNotificationCallback(
      base::BindLambdaForTesting([&](const PortalNotificationRequest& request) {
        add_notification_called = true;
        EXPECT_EQ("google.com\n\nBody text", request.body);
        EXPECT_EQ("google.com - Body text", request.markup_body);
      }));

  CreateNotificationBridgeLinux(
      TestParams().SetFdoNameHasOwner(false).SetPortalNameHasOwner(true));
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1")
          .SetMessage(u"Body text")
          .SetOriginUrl(GURL("https://google.com/search?q=test&ie=UTF8"))
          .GetResult(),
      nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_TRUE(add_notification_called);
}

TEST_F(NotificationPlatformBridgeLinuxTest, PortalFullSerialization) {
  fake_portal_notification_proxy_->SetPortalVersion(2);

  bool add_notification_called = false;
  fake_portal_notification_proxy_->SetAddNotificationCallback(
      base::BindLambdaForTesting([&](const PortalNotificationRequest& request) {
        add_notification_called = true;
        EXPECT_EQ("Full Title", request.title);
        EXPECT_EQ("Message text", request.body);
        EXPECT_FALSE(request.markup_body.empty());
        EXPECT_EQ("browser.web-notification", request.category);
        EXPECT_EQ("high", request.priority);
        EXPECT_EQ("default", request.default_action);
        ASSERT_EQ(1u, request.display_hints.size());
        EXPECT_EQ("show-as-new", request.display_hints[0]);
        EXPECT_TRUE(request.icon_has_fd);
      }));

  gfx::Image icon = gfx::test::CreateImage(16, 16);

  CreateNotificationBridgeLinux(
      TestParams().SetFdoNameHasOwner(false).SetPortalNameHasOwner(true));

  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1")
          .SetTitle(u"Full Title")
          .SetMessage(u"Message text")
          .SetPriority(message_center::HIGH_PRIORITY)
          .SetRenotify(true)
          .SetIcon(icon)
          .GetResult(),
      nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_TRUE(add_notification_called);
}

TEST_F(NotificationPlatformBridgeLinuxTest, PortalSystemPriorityMapsToUrgent) {
  fake_portal_notification_proxy_->SetPortalVersion(2);

  std::optional<std::string> priority;
  fake_portal_notification_proxy_->SetAddNotificationCallback(
      base::BindLambdaForTesting([&](const PortalNotificationRequest& request) {
        priority = request.priority;
      }));

  CreateNotificationBridgeLinux(
      TestParams().SetFdoNameHasOwner(false).SetPortalNameHasOwner(true));

  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1").SetSystemPriority().GetResult(), nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ("urgent", priority);
}

TEST_F(NotificationPlatformBridgeLinuxTest,
       PortalAddNotificationErrorRetryWithoutIcon) {
  fake_portal_notification_proxy_->SetPortalVersion(2);
  fake_portal_notification_proxy_->SetFailNextAddNotifications(1);

  bool second_attempt_had_no_icon = false;

  fake_portal_notification_proxy_->SetAddNotificationCallback(
      base::BindLambdaForTesting([&](const PortalNotificationRequest& request) {
        // Since attempt 1 failed before reaching ParsePortalRequest, callback
        // is only invoked on attempt 2 (retry without icon).
        EXPECT_FALSE(request.icon_has_fd);
        second_attempt_had_no_icon = true;
      }));

  gfx::Image icon = gfx::test::CreateImage(16, 16);

  CreateNotificationBridgeLinux(
      TestParams().SetFdoNameHasOwner(false).SetPortalNameHasOwner(true));

  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1").SetIcon(icon).GetResult(), nullptr);
  content::RunAllTasksUntilIdle();

  EXPECT_EQ(2, fake_portal_notification_proxy_->add_notification_calls());
  EXPECT_TRUE(second_attempt_had_no_icon);
}

TEST_F(NotificationPlatformBridgeLinuxTest, PortalAddNotificationError) {
  fake_portal_notification_proxy_->SetSimulateAddNotificationError(true);

  CreateNotificationBridgeLinux(
      TestParams().SetFdoNameHasOwner(false).SetPortalNameHasOwner(true));

  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1").GetResult(), nullptr);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(1, fake_portal_notification_proxy_->add_notification_calls());

  std::set<std::string> displayed_notifications;
  notification_bridge_linux_->GetDisplayed(
      profile(), base::BindLambdaForTesting(
                     [&](std::set<std::string> displayed, bool supports_sub) {
                       displayed_notifications = std::move(displayed);
                     }));
  content::RunAllTasksUntilIdle();
  EXPECT_TRUE(displayed_notifications.empty());
}

TEST_F(NotificationPlatformBridgeLinuxTest, WebAppDesktopEntry) {
  const std::string web_app_id =
      InstallTestWebApp(profile(), "Alpha PWA", GURL("https://alpha.example/"));

  base::ScopedTempDir data_home;
  ASSERT_TRUE(data_home.CreateUniqueTempDir());
  base::ScopedEnvironmentVariableOverride data_home_override(
      "XDG_DATA_HOME", data_home.GetPath().value());
  base::ScopedEnvironmentVariableOverride data_dirs_override(
      "XDG_DATA_DIRS", data_home.GetPath().Append("nonexistent").value());
  base::ScopedEnvironmentVariableOverride snap_override("SNAP");

  const std::string expected_desktop_id =
      shell_integration_linux::GetXdgAppIdForWebApp(web_app_id,
                                                    profile()->GetPath());
  const base::FilePath applications =
      data_home.GetPath().Append("applications");
  ASSERT_TRUE(base::CreateDirectory(applications));
  ASSERT_TRUE(
      base::WriteFile(applications.Append(expected_desktop_id + ".desktop"),
                      "[Desktop Entry]\nType=Application\nName=Alpha PWA\n"));

  CreateNotificationBridgeLinux(TestParams());
  message_center::NotifierId notifier_id(GURL("https://alpha.example"),
                                         u"Alpha PWA", web_app_id);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1", notifier_id)
          .SetIcon(gfx::test::CreateImage(64, 64))
          .GetResult(),
      nullptr);
  content::RunAllTasksUntilIdle();

  const auto& requests = fake_notification_proxy_->requests();
  ASSERT_EQ(1u, requests.size());
  EXPECT_EQ(expected_desktop_id, requests[0].desktop_entry);
  EXPECT_EQ("Alpha PWA", requests[0].app_name);
  EXPECT_EQ("", requests[0].app_icon);
  EXPECT_TRUE(base::EndsWith(requests[0].image_path, "/icon.png"));
  EXPECT_FALSE(base::PathExists(
      base::FilePath(requests[0].image_path).DirName().Append("logo.png")));

  // Disabling the kill switch restores browser attribution.
  base::test::ScopedFeatureList disabled_feature;
  disabled_feature.InitAndDisableFeature(kLinuxWebAppNotificationAttribution);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("2", notifier_id)
          .SetIcon(gfx::test::CreateImage(64, 64))
          .GetResult(),
      nullptr);
  content::RunAllTasksUntilIdle();

  ASSERT_EQ(2u, requests.size());
  EXPECT_NE(expected_desktop_id, requests[1].desktop_entry);
  EXPECT_EQ(l10n_util::GetStringUTF8(IDS_PRODUCT_NAME), requests[1].app_name);
  EXPECT_TRUE(base::EndsWith(requests[1].app_icon, "/logo.png"));
}

TEST_F(NotificationPlatformBridgeLinuxTest,
       WebAppWithoutInstalledDesktopEntryFallsBackToBrowser) {
  const std::string web_app_id = InstallTestWebApp(
      profile(), "Uninstalled PWA", GURL("https://alpha.example/"));

  base::ScopedTempDir data_home;
  ASSERT_TRUE(data_home.CreateUniqueTempDir());
  base::ScopedEnvironmentVariableOverride data_home_override(
      "XDG_DATA_HOME", data_home.GetPath().value());
  base::ScopedEnvironmentVariableOverride data_dirs_override(
      "XDG_DATA_DIRS", data_home.GetPath().Append("nonexistent").value());
  base::ScopedEnvironmentVariableOverride snap_override("SNAP");

  std::unique_ptr<base::Environment> env = base::Environment::Create();
  const std::string browser_desktop_id =
      base::FilePath(chrome::GetDesktopName(env.get()))
          .RemoveFinalExtension()
          .value();

  CreateNotificationBridgeLinux(TestParams());
  message_center::NotifierId notifier_id(GURL("https://alpha.example"),
                                         u"Uninstalled PWA", web_app_id);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1", notifier_id)
          .SetIcon(gfx::test::CreateImage(64, 64))
          .GetResult(),
      nullptr);
  content::RunAllTasksUntilIdle();

  const auto& requests = fake_notification_proxy_->requests();
  ASSERT_EQ(1u, requests.size());
  EXPECT_EQ(browser_desktop_id, requests[0].desktop_entry);
  EXPECT_EQ(l10n_util::GetStringUTF8(IDS_PRODUCT_NAME), requests[0].app_name);
  EXPECT_TRUE(base::EndsWith(requests[0].app_icon, "/logo.png"));
}

TEST_F(NotificationPlatformBridgeLinuxTest, WebAppPortalDesktopEntry) {
  const std::string web_app_id = InstallTestWebApp(
      profile(), "Portal PWA", GURL("https://portal.example/"));

  base::ScopedTempDir data_home;
  ASSERT_TRUE(data_home.CreateUniqueTempDir());
  base::ScopedEnvironmentVariableOverride data_home_override(
      "XDG_DATA_HOME", data_home.GetPath().value());
  base::ScopedEnvironmentVariableOverride data_dirs_override(
      "XDG_DATA_DIRS", data_home.GetPath().Append("nonexistent").value());
  base::ScopedEnvironmentVariableOverride snap_override("SNAP");

  std::unique_ptr<base::Environment> env = base::Environment::Create();
  const base::FilePath shortcut_filename =
      web_app::GetAppDesktopShortcutFilename(profile()->GetPath(), web_app_id);
  const base::FilePath portal_desktop_file(
      web_app::internals::GetPortalDesktopFileId(env.get(), shortcut_filename));
  const std::string expected_desktop_id =
      portal_desktop_file.RemoveFinalExtension().value();

  const base::FilePath applications =
      data_home.GetPath().Append("applications");
  ASSERT_TRUE(base::CreateDirectory(applications));
  ASSERT_TRUE(
      base::WriteFile(applications.Append(portal_desktop_file),
                      "[Desktop Entry]\nType=Application\nName=Portal PWA\n"));

  CreateNotificationBridgeLinux(TestParams());
  message_center::NotifierId notifier_id(GURL("https://portal.example"),
                                         u"Portal PWA", web_app_id);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1", notifier_id).GetResult(), nullptr);
  content::RunAllTasksUntilIdle();

  const auto& requests = fake_notification_proxy_->requests();
  ASSERT_EQ(1u, requests.size());
  EXPECT_EQ(expected_desktop_id, requests[0].desktop_entry);
  EXPECT_EQ("Portal PWA", requests[0].app_name);
}

TEST_F(NotificationPlatformBridgeLinuxTest, PerProfileDesktopEntry) {
  base::test::ScopedFeatureList feature_list(features::kLinuxPerProfileAppId);
  base::ScopedTempDir config_home;
  ASSERT_TRUE(config_home.CreateUniqueTempDir());
  base::ScopedEnvironmentVariableOverride config_override(
      "CHROME_CONFIG_HOME", config_home.GetPath().value());

  base::FilePath user_data_dir;
  ASSERT_TRUE(chrome::GetDefaultUserDataDirectory(&user_data_dir));
  const base::FilePath profile_1_path = user_data_dir.Append("Profile 1");
  ASSERT_TRUE(base::CreateDirectory(profile_1_path));

  TestingProfile::Builder profile_builder;
  profile_builder.SetPath(profile_1_path);
  std::unique_ptr<TestingProfile> profile_1 = profile_builder.Build();

  const std::string expected_desktop_id =
      shell_integration_linux::GetPerProfileDesktopId(profile_1_path);
  ASSERT_FALSE(expected_desktop_id.empty());
  shell_integration_linux::SetPerProfileDesktopEntryInstalled(profile_1_path,
                                                              true);
  base::ScopedClosureRunner reset_per_profile_desktop_entry(base::BindOnce(
      &shell_integration_linux::SetPerProfileDesktopEntryInstalled,
      profile_1_path, false));

  // An installed web app's desktop entry takes precedence.
  const std::string web_app_id = InstallTestWebApp(
      profile_1.get(), "Alpha PWA", GURL("https://alpha.example/"));
  base::ScopedTempDir data_home;
  ASSERT_TRUE(data_home.CreateUniqueTempDir());
  base::ScopedEnvironmentVariableOverride data_home_override(
      "XDG_DATA_HOME", data_home.GetPath().value());
  base::ScopedEnvironmentVariableOverride data_dirs_override(
      "XDG_DATA_DIRS", data_home.GetPath().Append("nonexistent").value());
  base::ScopedEnvironmentVariableOverride snap_override("SNAP");
  const std::string web_app_desktop_id =
      shell_integration_linux::GetXdgAppIdForWebApp(web_app_id, profile_1_path);
  const base::FilePath applications =
      data_home.GetPath().Append("applications");
  ASSERT_TRUE(base::CreateDirectory(applications));
  ASSERT_TRUE(base::WriteFile(
      applications.Append(web_app_desktop_id + ".desktop"), "[Desktop Entry]"));

  CreateNotificationBridgeLinux(TestParams());
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile_1.get(),
      NotificationBuilder("1").GetResult(), nullptr);
  message_center::NotifierId notifier_id(GURL("https://alpha.example"),
                                         u"Alpha PWA", web_app_id);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile_1.get(),
      NotificationBuilder("2", notifier_id).GetResult(), nullptr);
  content::RunAllTasksUntilIdle();

  const auto& requests = fake_notification_proxy_->requests();
  ASSERT_EQ(2u, requests.size());
  EXPECT_EQ(expected_desktop_id, requests[0].desktop_entry);
  EXPECT_EQ("", requests[0].app_icon);
  EXPECT_EQ(web_app_desktop_id, requests[1].desktop_entry);
  EXPECT_EQ("Alpha PWA", requests[1].app_name);
}

TEST_F(NotificationPlatformBridgeLinuxTest, WebAppNameFromRegistrar) {
  const std::string web_app_id = InstallTestWebApp(
      profile(), "Registry PWA", GURL("https://registry.example/"));
  auto hidden_info = web_app::WebAppInstallInfo::CreateWithStartUrlForTesting(
      GURL("https://hidden.example/"));
  hidden_info->title = u"Hidden PWA";
  const std::string hidden_app_id =
      web_app::test::InstallWebAppWithoutOsIntegration(profile(),
                                                       std::move(hidden_info));

  base::ScopedTempDir data_home;
  ASSERT_TRUE(data_home.CreateUniqueTempDir());
  base::ScopedEnvironmentVariableOverride data_home_override(
      "XDG_DATA_HOME", data_home.GetPath().value());
  base::ScopedEnvironmentVariableOverride data_dirs_override(
      "XDG_DATA_DIRS", data_home.GetPath().Append("nonexistent").value());
  base::ScopedEnvironmentVariableOverride snap_override("SNAP");
  const std::string web_app_desktop_id =
      shell_integration_linux::GetXdgAppIdForWebApp(web_app_id,
                                                    profile()->GetPath());
  const std::string hidden_desktop_id =
      shell_integration_linux::GetXdgAppIdForWebApp(hidden_app_id,
                                                    profile()->GetPath());
  const base::FilePath applications =
      data_home.GetPath().Append("applications");
  ASSERT_TRUE(base::CreateDirectory(applications));
  ASSERT_TRUE(base::WriteFile(
      applications.Append(web_app_desktop_id + ".desktop"), "[Desktop Entry]"));
  ASSERT_TRUE(base::WriteFile(
      applications.Append(hidden_desktop_id + ".desktop"), "[Desktop Entry]"));

  CreateNotificationBridgeLinux(TestParams());
  // Production web app notifications have no `NotifierId::title`.
  message_center::NotifierId notifier_id(GURL("https://registry.example/"),
                                         std::nullopt, web_app_id);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("1", notifier_id).GetResult(), nullptr);
  // Incognito notifications are not attributed to the web app.
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT,
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true),
      NotificationBuilder("2", notifier_id).GetResult(), nullptr);
  // Apps without OS notification support (e.g. non-OS-integrated or migrating)
  // fall back to the browser.
  message_center::NotifierId hidden_notifier_id(GURL("https://hidden.example/"),
                                                u"Hidden PWA", hidden_app_id);
  notification_bridge_linux_->Display(
      NotificationHandler::Type::WEB_PERSISTENT, profile(),
      NotificationBuilder("3", hidden_notifier_id).GetResult(), nullptr);
  content::RunAllTasksUntilIdle();

  const auto& requests = fake_notification_proxy_->requests();
  ASSERT_EQ(3u, requests.size());
  EXPECT_EQ(web_app_desktop_id, requests[0].desktop_entry);
  EXPECT_EQ("Registry PWA", requests[0].app_name);
  EXPECT_NE(web_app_desktop_id, requests[1].desktop_entry);
  EXPECT_EQ(l10n_util::GetStringUTF8(IDS_PRODUCT_NAME), requests[1].app_name);
  EXPECT_NE(hidden_desktop_id, requests[2].desktop_entry);
  EXPECT_EQ(l10n_util::GetStringUTF8(IDS_PRODUCT_NAME), requests[2].app_name);
}
