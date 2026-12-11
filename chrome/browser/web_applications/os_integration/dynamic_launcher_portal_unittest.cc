// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/os_integration/dynamic_launcher_portal.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/nix/xdg_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "components/dbus/utils/read_value.h"
#include "components/dbus/utils/variant.h"
#include "components/dbus/utils/write_value.h"
#include "components/dbus/xdg/portal_constants.h"
#include "components/dbus/xdg/request.h"
#include "content/public/test/browser_task_environment.h"
#include "dbus/message.h"
#include "dbus/mock_bus.h"
#include "dbus/mock_object_proxy.h"
#include "dbus/object_path.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

using ::testing::_;
using ::testing::Return;

namespace web_app {

namespace {

// GMock matcher to check the interface and member names of a D-Bus method call.
MATCHER_P2(MethodCallIs, interface_name, member_name, "") {
  return arg &&
         ExplainMatchResult(interface_name, arg->GetInterface(),
                            result_listener) &&
         ExplainMatchResult(member_name, arg->GetMember(), result_listener);
}

}  // namespace

class DynamicLauncherPortalTest : public testing::Test {
 protected:
  void SetUp() override {
    mock_bus_ = base::MakeRefCounted<dbus::MockBus>(dbus::Bus::Options());
    mock_proxy_ = base::MakeRefCounted<dbus::MockObjectProxy>(
        mock_bus_.get(), dbus_xdg::kPortalServiceName,
        dbus::ObjectPath(dbus_xdg::kPortalObjectPath));
    mock_request_proxy_ = base::MakeRefCounted<dbus::MockObjectProxy>(
        mock_bus_.get(), dbus_xdg::kPortalServiceName,
        dbus::ObjectPath("/org/freedesktop/portal/desktop/request/1_42/t"));
    mock_dbus_proxy_ = base::MakeRefCounted<dbus::MockObjectProxy>(
        mock_bus_.get(), DBUS_SERVICE_DBUS, dbus::ObjectPath(DBUS_PATH_DBUS));

    ON_CALL(*mock_bus_, GetConnectionName()).WillByDefault(Return(":1.42"));
    ON_CALL(*mock_bus_, GetObjectProxy(dbus_xdg::kPortalServiceName, _))
        .WillByDefault(Return(mock_request_proxy_.get()));
    ON_CALL(*mock_bus_,
            GetObjectProxy(dbus_xdg::kPortalServiceName,
                           dbus::ObjectPath(dbus_xdg::kPortalObjectPath)))
        .WillByDefault(Return(mock_proxy_.get()));

    ON_CALL(*mock_request_proxy_,
            ConnectToSignal("org.freedesktop.portal.Request", "Response", _, _))
        .WillByDefault(
            [this](const std::string& interface_name,
                   const std::string& signal_name,
                   dbus::ObjectProxy::SignalCallback signal_callback,
                   dbus::ObjectProxy::OnConnectedCallback connected_callback) {
              response_signal_callback_ = std::move(signal_callback);
              std::move(connected_callback)
                  .Run(interface_name, signal_name, true);
            });

    ON_CALL(*mock_bus_,
            GetObjectProxy(DBUS_SERVICE_DBUS, dbus::ObjectPath(DBUS_PATH_DBUS)))
        .WillByDefault(Return(mock_dbus_proxy_.get()));

    ON_CALL(*mock_proxy_, SetNameOwnerChangedCallback(_))
        .WillByDefault(Return());

    // Default mock behavior for NameHasOwner:
    ON_CALL(*mock_dbus_proxy_, CallMethod(_, _, _))
        .WillByDefault([this](dbus::MethodCall* method_call, int timeout_ms,
                              dbus::ObjectProxy::ResponseCallback callback) {
          if (method_call->GetMember() == "NameHasOwner") {
            dbus::MessageReader reader(method_call);
            std::string service_name;
            reader.PopString(&service_name);
            bool exists = service_owners_[service_name];
            auto response = dbus::Response::CreateEmpty();
            dbus::MessageWriter writer(response.get());
            writer.AppendBool(exists);
            std::move(callback).Run(response.get());
            return;
          }
          LOG(WARNING) << "Unexpected dbus_proxy CallMethod member: "
                       << method_call->GetMember();
          std::move(callback).Run(nullptr);
        });

    // Default mock behavior for CallMethodWithErrorResponse (Properties.Get):
    ON_CALL(*mock_proxy_, CallMethodWithErrorResponse(_, _, _))
        .WillByDefault(
            [this](dbus::MethodCall* method_call, int timeout_ms,
                   dbus::ObjectProxy::ResponseOrErrorCallback callback) {
              if (method_call->GetInterface() == DBUS_INTERFACE_PROPERTIES &&
                  method_call->GetMember() == "Get") {
                dbus::MessageReader reader(method_call);
                std::string iface;
                std::string prop;
                if (reader.PopString(&iface) && reader.PopString(&prop)) {
                  auto key = std::make_pair(iface, prop);
                  auto it = uint32_properties_.find(key);
                  if (it != uint32_properties_.end() &&
                      it->second.has_value()) {
                    auto response = dbus::Response::CreateEmpty();
                    dbus::MessageWriter writer(response.get());
                    writer.AppendVariantOfUint32(*it->second);
                    std::move(callback).Run(response.get(), nullptr);
                    return;
                  }
                }
              } else if (method_call->GetMember() == "Get") {
                LOG(WARNING) << "CallMethodWithErrorResponse for Get on "
                                "unexpected interface: "
                             << method_call->GetInterface();
              } else {
                LOG(WARNING)
                    << "CallMethodWithErrorResponse for unexpected method: "
                    << method_call->GetInterface() << "."
                    << method_call->GetMember();
              }
              auto response = dbus::Response::CreateEmpty();
              std::move(callback).Run(response.get(), nullptr);
            });

    // Default mock behavior for CallMethod (e.g. portal version checks):
    ON_CALL(*mock_proxy_, CallMethod(_, _, _))
        .WillByDefault([this](dbus::MethodCall* method_call, int timeout_ms,
                              dbus::ObjectProxy::ResponseCallback callback) {
          if (method_call->GetInterface() == DBUS_INTERFACE_PROPERTIES &&
              method_call->GetMember() == "Get") {
            dbus::MessageReader reader(method_call);
            std::string iface;
            std::string prop;
            if (reader.PopString(&iface) && reader.PopString(&prop)) {
              auto key = std::make_pair(iface, prop);
              auto it = uint32_properties_.find(key);
              if (it != uint32_properties_.end() && it->second.has_value()) {
                auto response = dbus::Response::CreateEmpty();
                dbus::MessageWriter writer(response.get());
                writer.AppendVariantOfUint32(*it->second);
                std::move(callback).Run(response.get());
                return;
              }
            }
          } else if (method_call->GetMember() == "Get") {
            LOG(WARNING) << "CallMethod for Get on unexpected interface: "
                         << method_call->GetInterface();
          } else {
            LOG(WARNING) << "CallMethod for unexpected method: "
                         << method_call->GetInterface() << "."
                         << method_call->GetMember();
          }
          std::move(callback).Run(nullptr);
        });
  }

  void TearDown() override {
    // D-Bus mock objects are reference-counted and retained by async callbacks
    // past test teardown, requiring AllowLeak to suppress GMock exit warnings.
    testing::Mock::AllowLeak(mock_proxy_.get());
    testing::Mock::AllowLeak(mock_request_proxy_.get());
    testing::Mock::AllowLeak(mock_dbus_proxy_.get());
    testing::Mock::AllowLeak(mock_bus_.get());
  }

  // Expects one PrepareInstall call, passes parsed `(name, options)` to
  // `verify_args`, and asynchronously emits a portal Request.Response signal.
  void ExpectPrepareInstallAndRespond(
      uint32_t response_code,
      dbus_xdg::Dictionary response_results,
      base::OnceCallback<void(const std::string& name,
                              dbus_xdg::Dictionary& options)> verify_args =
          base::DoNothing()) {
    EXPECT_CALL(*mock_proxy_, CallMethodWithErrorResponse(
                                  MethodCallIs(kDynamicLauncherInterfaceName,
                                               "PrepareInstall"),
                                  _, _))
        .WillOnce(
            [this, response_code,
             response_results = std::move(response_results),
             verify_args = std::move(verify_args)](
                dbus::MethodCall* method_call, int timeout_ms,
                dbus::ObjectProxy::ResponseOrErrorCallback callback) mutable {
              dbus::MessageReader reader(method_call);
              std::string parent_window, name;
              dbus::MessageReader icon_reader(nullptr);
              EXPECT_TRUE(reader.PopString(&parent_window));
              EXPECT_TRUE(reader.PopString(&name));
              EXPECT_TRUE(reader.PopVariant(&icon_reader));
              auto options =
                  dbus_utils::ReadValue<dbus_xdg::Dictionary>(reader);
              ASSERT_TRUE(options);
              auto handle_it = options->find("handle_token");
              ASSERT_NE(handle_it, options->end());
              auto handle_token =
                  std::move(handle_it->second).Take<std::string>();
              ASSERT_TRUE(handle_token);
              dbus::ObjectPath request_path(
                  base::nix::XdgDesktopPortalRequestPath(":1.42",
                                                         *handle_token));
              std::move(verify_args).Run(name, *options);

              auto signal_callback = response_signal_callback_;
              base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
                  FROM_HERE,
                  base::BindOnce(
                      [](dbus::ObjectPath request_path, uint32_t response_code,
                         dbus_xdg::Dictionary results,
                         dbus::ObjectProxy::ResponseOrErrorCallback method_cb,
                         dbus::ObjectProxy::SignalCallback signal_cb) {
                        auto response = dbus::Response::CreateEmpty();
                        dbus::MessageWriter resp_writer(response.get());
                        resp_writer.AppendObjectPath(request_path);
                        std::move(method_cb).Run(response.get(), nullptr);

                        dbus::Signal signal("org.freedesktop.portal.Request",
                                            "Response");
                        dbus::MessageWriter sig_writer(&signal);
                        sig_writer.AppendUint32(response_code);
                        dbus_utils::WriteValue(sig_writer, results);
                        signal_cb.Run(&signal);
                      },
                      std::move(request_path), response_code,
                      std::move(response_results), std::move(callback),
                      std::move(signal_callback)));
            });
  }

  void SetServiceOwnerExists(std::string_view service_name, bool exists) {
    service_owners_[std::string(service_name)] = exists;
  }

  void SetPropertyUint32(std::string_view interface_name,
                         std::string_view property_name,
                         uint32_t value) {
    uint32_properties_[std::make_pair(std::string(interface_name),
                                      std::string(property_name))] = value;
  }

  void SetPropertyError(std::string_view interface_name,
                        std::string_view property_name) {
    uint32_properties_[std::make_pair(std::string(interface_name),
                                      std::string(property_name))] =
        std::nullopt;
  }

  content::BrowserTaskEnvironment task_environment_;
  scoped_refptr<dbus::MockBus> mock_bus_;
  scoped_refptr<dbus::MockObjectProxy> mock_proxy_;
  scoped_refptr<dbus::MockObjectProxy> mock_request_proxy_;
  scoped_refptr<dbus::MockObjectProxy> mock_dbus_proxy_;
  dbus::ObjectProxy::SignalCallback response_signal_callback_;

  std::map<std::string, bool> service_owners_;
  std::map<std::pair<std::string, std::string>, std::optional<uint32_t>>
      uint32_properties_;
};

TEST_F(DynamicLauncherPortalTest, InstallSuccess) {
  EXPECT_CALL(*mock_proxy_,
              CallMethodWithErrorResponse(
                  MethodCallIs(kDynamicLauncherInterfaceName, "Install"), _, _))
      .WillOnce([](dbus::MethodCall* method_call, int timeout_ms,
                   dbus::ObjectProxy::ResponseOrErrorCallback callback) {
        dbus::MessageReader reader(method_call);
        std::string token, desktop_file_id, desktop_entry;
        EXPECT_TRUE(reader.PopString(&token));
        EXPECT_TRUE(reader.PopString(&desktop_file_id));
        EXPECT_TRUE(reader.PopString(&desktop_entry));
        EXPECT_EQ(token, "token_123");
        EXPECT_EQ(desktop_file_id, "app.desktop");
        EXPECT_EQ(desktop_entry, "[Desktop Entry]\nExec=app");

        dbus::MessageReader options_reader(nullptr);
        EXPECT_TRUE(reader.PopArray(&options_reader));
        EXPECT_FALSE(options_reader.HasMoreData());

        auto response = dbus::Response::CreateEmpty();
        std::move(callback).Run(response.get(), nullptr);
      });

  base::test::TestFuture<bool> future;
  DynamicLauncherPortal portal(mock_bus_);
  portal.Install("token_123", "app.desktop", "[Desktop Entry]\nExec=app",
                 future.GetCallback());
  EXPECT_TRUE(future.Get());
}

TEST_F(DynamicLauncherPortalTest, UninstallSuccess) {
  EXPECT_CALL(
      *mock_proxy_,
      CallMethodWithErrorResponse(
          MethodCallIs(kDynamicLauncherInterfaceName, "Uninstall"), _, _))
      .WillOnce([](dbus::MethodCall* method_call, int timeout_ms,
                   dbus::ObjectProxy::ResponseOrErrorCallback callback) {
        dbus::MessageReader reader(method_call);
        std::string desktop_file_id;
        EXPECT_TRUE(reader.PopString(&desktop_file_id));
        EXPECT_EQ(desktop_file_id, "app.desktop");

        auto response = dbus::Response::CreateEmpty();
        std::move(callback).Run(response.get(), nullptr);
      });

  base::test::TestFuture<bool> future;
  DynamicLauncherPortal portal(mock_bus_);
  portal.Uninstall("app.desktop", future.GetCallback());
  EXPECT_TRUE(future.Get());
}

TEST_F(DynamicLauncherPortalTest, PrepareInstallEmptyIcon) {
  base::test::TestFuture<base::expected<std::string, PrepareInstallError>>
      future;
  DynamicLauncherPortal portal(mock_bus_);
  portal.PrepareInstall("App Name", {}, GURL("https://example.com"),
                        future.GetCallback());
  EXPECT_EQ(future.Get(), base::unexpected(PrepareInstallError::kFailed));
}

TEST_F(DynamicLauncherPortalTest, PrepareInstallSanitizesArgsAndFallsBack) {
  EXPECT_CALL(
      *mock_proxy_,
      CallMethodWithErrorResponse(
          MethodCallIs(kDynamicLauncherInterfaceName, "PrepareInstall"), _, _))
      .WillOnce([](dbus::MethodCall* method_call, int timeout_ms,
                   dbus::ObjectProxy::ResponseOrErrorCallback callback) {
        dbus::MessageReader reader(method_call);
        std::string parent_window, name;
        dbus::MessageReader icon_reader(nullptr);
        EXPECT_TRUE(reader.PopString(&parent_window));
        EXPECT_TRUE(reader.PopString(&name));
        EXPECT_TRUE(reader.PopVariant(&icon_reader));
        auto options = dbus_utils::ReadValue<dbus_xdg::Dictionary>(reader);
        ASSERT_TRUE(options);
        EXPECT_EQ(name, "AppName");
        EXPECT_EQ(std::move(options->at("target")).Take<std::string>(),
                  "https://example.com:8443");
        // Fail the method call asynchronously, as a broken portal backend
        // would.
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE,
            base::BindOnce(std::move(callback),
                           static_cast<dbus::Response*>(nullptr),
                           static_cast<dbus::ErrorResponse*>(nullptr)));
      });

  base::test::TestFuture<base::expected<std::string, PrepareInstallError>>
      future;
  DynamicLauncherPortal portal(mock_bus_);
  // U+FFFF and invalid bytes would CHECK in dbus::MessageWriter; embedded NUL
  // would truncate the string; CR/LF are stripped like shell_integration_linux.
  std::string raw_name("App\xEF\xBF\xBF\xFF\0\r\nName", 14);
  portal.PrepareInstall(raw_name, {1, 2, 3},
                        GURL("https://user:pass@example.com:8443/a?b#c"),
                        future.GetCallback());
  EXPECT_EQ(future.Get(), base::unexpected(PrepareInstallError::kFailed));
}

TEST_F(DynamicLauncherPortalTest, PrepareInstallEmptySanitizedName) {
  DynamicLauncherPortal portal(mock_bus_);

  // Falls back to serialized origin when sanitized name is empty.
  dbus_xdg::Dictionary results;
  results["token"] = dbus_utils::Variant::Wrap<"s">(std::string("tok_origin"));
  ExpectPrepareInstallAndRespond(
      /*response_code=*/0, std::move(results),
      base::BindLambdaForTesting(
          [](const std::string& name, dbus_xdg::Dictionary&) {
            EXPECT_EQ(name, "https://example.com");
          }));
  base::test::TestFuture<base::expected<std::string, PrepareInstallError>>
      fallback_future;
  portal.PrepareInstall(std::string("\0\r\n\xFF", 4), {1, 2, 3},
                        GURL("https://example.com/app"),
                        fallback_future.GetCallback());
  EXPECT_EQ(fallback_future.Get(), "tok_origin");

  // Fails without a D-Bus call when both sanitized name and origin are
  // unusable.
  EXPECT_CALL(*mock_proxy_, CallMethodWithErrorResponse(_, _, _)).Times(0);
  base::test::TestFuture<base::expected<std::string, PrepareInstallError>>
      opaque_future;
  portal.PrepareInstall(std::string("\0\r\n", 3), {1, 2, 3},
                        GURL("data:text/html,hi"), opaque_future.GetCallback());
  EXPECT_EQ(opaque_future.Get(),
            base::unexpected(PrepareInstallError::kFailed));
}

TEST_F(DynamicLauncherPortalTest, PrepareInstallUserCancelled) {
  ExpectPrepareInstallAndRespond(/*response_code=*/1, {});

  base::test::TestFuture<base::expected<std::string, PrepareInstallError>>
      future;
  DynamicLauncherPortal portal(mock_bus_);
  portal.PrepareInstall("App", {1, 2, 3}, GURL("https://example.com"),
                        future.GetCallback());
  EXPECT_EQ(future.Get(),
            base::unexpected(PrepareInstallError::kUserCancelled));
}

TEST_F(DynamicLauncherPortalTest, PrepareInstallOtherErrorAndInvalidToken) {
  DynamicLauncherPortal portal(mock_bus_);

  // Response code 2 (non-user-cancelled portal error).
  ExpectPrepareInstallAndRespond(/*response_code=*/2, {});
  base::test::TestFuture<base::expected<std::string, PrepareInstallError>>
      code2_future;
  portal.PrepareInstall("App", {1, 2, 3}, GURL("https://example.com"),
                        code2_future.GetCallback());
  EXPECT_EQ(code2_future.Get(), base::unexpected(PrepareInstallError::kFailed));

  // Success response missing "token".
  ExpectPrepareInstallAndRespond(/*response_code=*/0, {});
  base::test::TestFuture<base::expected<std::string, PrepareInstallError>>
      missing_future;
  portal.PrepareInstall("App", {1, 2, 3}, GURL("https://example.com"),
                        missing_future.GetCallback());
  EXPECT_EQ(missing_future.Get(),
            base::unexpected(PrepareInstallError::kFailed));

  // Success response with wrong type for "token".
  dbus_xdg::Dictionary bad_type_results;
  bad_type_results["token"] = dbus_utils::Variant::Wrap<"u">(42u);
  ExpectPrepareInstallAndRespond(/*response_code=*/0,
                                 std::move(bad_type_results));
  base::test::TestFuture<base::expected<std::string, PrepareInstallError>>
      bad_type_future;
  portal.PrepareInstall("App", {1, 2, 3}, GURL("https://example.com"),
                        bad_type_future.GetCallback());
  EXPECT_EQ(bad_type_future.Get(),
            base::unexpected(PrepareInstallError::kFailed));

  // Success response with empty "token".
  dbus_xdg::Dictionary empty_token_results;
  empty_token_results["token"] = dbus_utils::Variant::Wrap<"s">(std::string());
  ExpectPrepareInstallAndRespond(/*response_code=*/0,
                                 std::move(empty_token_results));
  base::test::TestFuture<base::expected<std::string, PrepareInstallError>>
      empty_token_future;
  portal.PrepareInstall("App", {1, 2, 3}, GURL("https://example.com"),
                        empty_token_future.GetCallback());
  EXPECT_EQ(empty_token_future.Get(),
            base::unexpected(PrepareInstallError::kFailed));
}

TEST_F(DynamicLauncherPortalTest, PrepareInstallOmitsTargetForOpaqueOrInvalid) {
  DynamicLauncherPortal portal(mock_bus_);

  for (const GURL& url : {GURL("data:text/html,hi"), GURL()}) {
    dbus_xdg::Dictionary results;
    results["token"] = dbus_utils::Variant::Wrap<"s">(std::string("tok_ok"));
    ExpectPrepareInstallAndRespond(
        /*response_code=*/0, std::move(results),
        base::BindLambdaForTesting(
            [](const std::string& name, dbus_xdg::Dictionary& options) {
              EXPECT_EQ(name, "App");
              EXPECT_EQ(options.find("target"), options.end());
            }));
    base::test::TestFuture<base::expected<std::string, PrepareInstallError>>
        future;
    portal.PrepareInstall("App", {1, 2, 3}, url, future.GetCallback());
    EXPECT_EQ(future.Get(), "tok_ok");
  }
}

TEST_F(DynamicLauncherPortalTest, InstallAndUninstallRejectInvalidStrings) {
  EXPECT_CALL(*mock_proxy_, CallMethodWithErrorResponse(_, _, _)).Times(0);

  DynamicLauncherPortal portal(mock_bus_);
  const std::string invalid_utf8 = "\xFF";
  const std::string noncharacter = "\xEF\xBF\xBF";
  const std::string embedded_nul("a\0b", 3);

  for (const std::string& bad : {invalid_utf8, noncharacter, embedded_nul}) {
    base::test::TestFuture<bool> token_future;
    portal.Install(bad, "app.desktop", "[Desktop Entry]",
                   token_future.GetCallback());
    EXPECT_FALSE(token_future.Get());

    base::test::TestFuture<bool> id_future;
    portal.Install("token_123", bad, "[Desktop Entry]",
                   id_future.GetCallback());
    EXPECT_FALSE(id_future.Get());

    base::test::TestFuture<bool> entry_future;
    portal.Install("token_123", "app.desktop", bad, entry_future.GetCallback());
    EXPECT_FALSE(entry_future.Get());

    base::test::TestFuture<bool> uninstall_future;
    portal.Uninstall(bad, uninstall_future.GetCallback());
    EXPECT_FALSE(uninstall_future.Get());
  }
}

TEST_F(DynamicLauncherPortalTest, IsAvailableWebappSupported) {
  SetServiceOwnerExists(dbus_xdg::kPortalServiceName, true);
  SetPropertyUint32(kDynamicLauncherInterfaceName, "version", 1);
  SetPropertyUint32(kDynamicLauncherInterfaceName, "SupportedLauncherTypes", 2);

  base::test::TestFuture<bool> future;
  DynamicLauncherPortal portal(mock_bus_);
  portal.IsAvailable(future.GetCallback());
  EXPECT_TRUE(future.Get());
}

TEST_F(DynamicLauncherPortalTest, IsAvailableNoWebappSupport) {
  SetServiceOwnerExists(dbus_xdg::kPortalServiceName, true);
  SetPropertyUint32(kDynamicLauncherInterfaceName, "version", 1);
  SetPropertyUint32(kDynamicLauncherInterfaceName, "SupportedLauncherTypes", 1);

  base::test::TestFuture<bool> future;
  DynamicLauncherPortal portal(mock_bus_);
  portal.IsAvailable(future.GetCallback());
  EXPECT_FALSE(future.Get());
}

}  // namespace web_app
