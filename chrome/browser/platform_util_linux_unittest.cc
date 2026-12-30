// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/platform_util.h"

#include <sys/stat.h>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/nix/xdg_util.h"
#include "base/scoped_environment_variable_override.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "chrome/browser/shell_integration.h"
#include "components/dbus/xdg/portal.h"
#include "components/dbus/xdg/portal_constants.h"
#include "content/public/test/browser_task_environment.h"
#include "dbus/message.h"
#include "dbus/mock_bus.h"
#include "dbus/mock_object_proxy.h"
#include "dbus/object_path.h"
#include "net/base/filename_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "url/gurl.h"

namespace platform_util {

namespace {

using ::testing::_;
using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::Return;
using ::testing::UnorderedElementsAre;

constexpr char kConnectionName[] = ":1.42";
constexpr char kOpenUriInterface[] = "org.freedesktop.portal.OpenURI";
constexpr char kRequestInterface[] = "org.freedesktop.portal.Request";
constexpr char kFileManagerServiceName[] = "org.freedesktop.FileManager1";
constexpr char kFileManagerObjectPath[] = "/org/freedesktop/FileManager1";

struct LaunchedCommand {
  std::string command;
  base::FilePath working_directory;
  std::string arg;

  bool operator==(const LaunchedCommand&) const = default;
};

struct PortalCall {
  std::string method;
  std::string uri;

  bool operator==(const PortalCall&) const = default;
};

class PlatformUtilLinuxTest : public testing::Test {
 protected:
  void SetUp() override {
    dbus_xdg::SetPortalStateForTesting(dbus_xdg::PortalRegistrarState::kIdle);
    bus_ = base::MakeRefCounted<testing::NiceMock<dbus::MockBus>>(
        dbus::Bus::Options());
    dbus_proxy_ =
        base::MakeRefCounted<testing::NiceMock<dbus::MockObjectProxy>>(
            bus_.get(), DBUS_SERVICE_DBUS, dbus::ObjectPath(DBUS_PATH_DBUS));
    portal_proxy_ =
        base::MakeRefCounted<testing::NiceMock<dbus::MockObjectProxy>>(
            bus_.get(), dbus_xdg::kPortalServiceName,
            dbus::ObjectPath(dbus_xdg::kPortalObjectPath));
    request_proxy_ =
        base::MakeRefCounted<testing::NiceMock<dbus::MockObjectProxy>>(
            bus_.get(), dbus_xdg::kPortalServiceName,
            dbus::ObjectPath("/org/freedesktop/portal/desktop/request/1_42/t"));
    file_manager_proxy_ =
        base::MakeRefCounted<testing::NiceMock<dbus::MockObjectProxy>>(
            bus_.get(), kFileManagerServiceName,
            dbus::ObjectPath(kFileManagerObjectPath));

    ON_CALL(*bus_, GetConnectionName()).WillByDefault(Return(kConnectionName));
    ON_CALL(*bus_, GetOriginTaskRunner())
        .WillByDefault(
            Return(task_environment_.GetMainThreadTaskRunner().get()));
    ON_CALL(*bus_,
            GetObjectProxy(DBUS_SERVICE_DBUS, dbus::ObjectPath(DBUS_PATH_DBUS)))
        .WillByDefault(Return(dbus_proxy_.get()));
    ON_CALL(*bus_, GetObjectProxy(kFileManagerServiceName,
                                  dbus::ObjectPath(kFileManagerObjectPath)))
        .WillByDefault(Return(file_manager_proxy_.get()));
    ON_CALL(*bus_, GetObjectProxy(dbus_xdg::kPortalServiceName, _))
        .WillByDefault([this](std::string_view, const dbus::ObjectPath& path) {
          if (path.value() == dbus_xdg::kPortalObjectPath) {
            return portal_proxy_.get();
          }
          request_path_ = path;
          return request_proxy_.get();
        });
    ON_CALL(*bus_, RemoveObjectProxy(dbus_xdg::kPortalServiceName, _, _))
        .WillByDefault([this](std::string_view, const dbus::ObjectPath&,
                              base::OnceClosure callback) {
          ++removed_request_proxies_;
          if (callback) {
            std::move(callback).Run();
          }
          return true;
        });

    ON_CALL(*dbus_proxy_, CallMethod(_, _, _))
        .WillByDefault([this](dbus::MethodCall* call, int,
                              dbus::ObjectProxy::ResponseCallback callback) {
          ++dbus_check_calls_;
          call->SetSerial(1);
          auto response = dbus::Response::CreateEmpty();
          dbus::MessageWriter writer(response.get());
          if (call->GetMember() == "NameHasOwner") {
            dbus::MessageReader reader(call);
            std::string service;
            ASSERT_TRUE(reader.PopString(&service));
            bool has_owner = false;
            if (service == dbus_xdg::kPortalServiceName) {
              has_owner = portal_available_;
            } else if (service == kFileManagerServiceName) {
              has_owner = file_manager_available_;
            }
            writer.AppendBool(has_owner);
          } else if (call->GetMember() == "ListActivatableNames") {
            writer.AppendArrayOfStrings({});
          } else {
            std::move(callback).Run(nullptr);
            return;
          }
          std::move(callback).Run(response.get());
        });

    ON_CALL(*portal_proxy_, CallMethod(_, _, _))
        .WillByDefault([this](dbus::MethodCall* call, int,
                              dbus::ObjectProxy::ResponseCallback callback) {
          if (call->GetInterface() == DBUS_INTERFACE_PROPERTIES &&
              call->GetMember() == "Get") {
            dbus::MessageReader reader(call);
            std::string interface_name;
            std::string property_name;
            ASSERT_TRUE(reader.PopString(&interface_name));
            ASSERT_TRUE(reader.PopString(&property_name));
            if (interface_name == kOpenUriInterface &&
                property_name == "version") {
              ++version_queries_;
              if (open_uri_version_ == 0) {
                std::move(callback).Run(nullptr);
                return;
              }
              call->SetSerial(1);
              auto response = dbus::Response::CreateEmpty();
              dbus::MessageWriter writer(response.get());
              writer.AppendVariantOfUint32(open_uri_version_);
              std::move(callback).Run(response.get());
              return;
            }
          }
          std::move(callback).Run(nullptr);
        });

    ON_CALL(*request_proxy_,
            ConnectToSignal(kRequestInterface, "Response", _, _))
        .WillByDefault(
            [this](
                std::string_view interface_name, std::string_view signal_name,
                dbus::ObjectProxy::SignalCallback signal_callback,
                dbus::ObjectProxy::OnConnectedCallback on_connected_callback) {
              response_signal_callback_ = std::move(signal_callback);
              std::move(on_connected_callback)
                  .Run(std::string(interface_name), std::string(signal_name),
                       true);
            });

    ON_CALL(*portal_proxy_, CallMethodWithErrorResponse(_, _, _))
        .WillByDefault(
            [this](dbus::MethodCall* call, int,
                   dbus::ObjectProxy::ResponseOrErrorCallback callback) {
              if (call->GetInterface() == dbus_xdg::kRegistryInterface &&
                  call->GetMember() == dbus_xdg::kMethodRegister) {
                auto response = dbus::Response::CreateEmpty();
                std::move(callback).Run(response.get(), nullptr);
                return;
              }
              EXPECT_EQ(call->GetInterface(), kOpenUriInterface);
              if (call->GetMember() == "SchemeSupported") {
                dbus::MessageReader reader(call);
                std::string scheme;
                ASSERT_TRUE(reader.PopString(&scheme));
                scheme_supported_calls_.push_back(scheme);
                auto response = dbus::Response::CreateEmpty();
                dbus::MessageWriter writer(response.get());
                writer.AppendBool(supported_schemes_.contains(scheme));
                std::move(callback).Run(response.get(), nullptr);
                return;
              }
              dbus::MessageReader reader(call);
              std::string parent_window;
              ASSERT_TRUE(reader.PopString(&parent_window));
              PortalCall recorded;
              recorded.method = call->GetMember();
              if (call->GetMember() == "OpenURI") {
                ASSERT_TRUE(reader.PopString(&recorded.uri));
              } else if (call->GetMember() == "OpenFile" ||
                         call->GetMember() == "OpenDirectory") {
                base::ScopedFD fd;
                ASSERT_TRUE(reader.PopFileDescriptor(&fd));
                EXPECT_TRUE(fd.is_valid());
              }
              portal_calls_.push_back(std::move(recorded));

              call->SetSerial(2);
              auto response = dbus::Response::CreateEmpty();
              dbus::MessageWriter writer(response.get());
              writer.AppendObjectPath(request_path_);
              std::move(callback).Run(response.get(), nullptr);
            });

    ON_CALL(*file_manager_proxy_, CallMethodWithErrorResponse(_, _, _))
        .WillByDefault(
            [this](dbus::MethodCall* call, int,
                   dbus::ObjectProxy::ResponseOrErrorCallback callback) {
              EXPECT_EQ(call->GetInterface(), kFileManagerServiceName);
              EXPECT_EQ(call->GetMember(), "ShowItems");
              ++file_manager_show_items_calls_;
              auto response = dbus::Response::CreateEmpty();
              std::move(callback).Run(response.get(), nullptr);
            });

    SetPortalHooksForTesting(
        bus_,
        base::BindLambdaForTesting([this](const std::string& command,
                                          const base::FilePath& working_dir,
                                          const std::string& arg) {
          launched_commands_.push_back({command, working_dir, arg});
        }));
  }

  void TearDown() override {
    SetPortalHooksForTesting(nullptr, {});
    dbus_xdg::SetPortalStateForTesting(dbus_xdg::PortalRegistrarState::kIdle);
  }

  void EmitPortalResponse(uint32_t response_code) {
    ASSERT_TRUE(response_signal_callback_);
    dbus::Signal signal(kRequestInterface, "Response");
    signal.SetSerial(3);
    dbus::MessageWriter writer(&signal);
    writer.AppendUint32(response_code);
    dbus::MessageWriter dict_writer(nullptr);
    writer.OpenArray("{sv}", &dict_writer);
    writer.CloseContainer(&dict_writer);
    response_signal_callback_.Run(&signal);
  }

  content::BrowserTaskEnvironment task_environment_;
  scoped_refptr<dbus::MockBus> bus_;
  scoped_refptr<dbus::MockObjectProxy> dbus_proxy_;
  scoped_refptr<dbus::MockObjectProxy> portal_proxy_;
  scoped_refptr<dbus::MockObjectProxy> request_proxy_;
  scoped_refptr<dbus::MockObjectProxy> file_manager_proxy_;
  dbus::ObjectPath request_path_{
      "/org/freedesktop/portal/desktop/request/1_42/default"};
  dbus::ObjectProxy::SignalCallback response_signal_callback_;

  bool portal_available_ = true;
  bool file_manager_available_ = false;
  uint32_t open_uri_version_ = 5;
  base::flat_set<std::string> supported_schemes_;

  int dbus_check_calls_ = 0;
  int version_queries_ = 0;
  int removed_request_proxies_ = 0;
  int file_manager_show_items_calls_ = 0;
  std::vector<std::string> scheme_supported_calls_;
  std::vector<PortalCall> portal_calls_;
  std::vector<LaunchedCommand> launched_commands_;
};

// On unsandboxed host installs, OpenExternal() bypasses
// org.freedesktop.portal.OpenURI entirely and uses xdg-open / xdg-email, so
// schemes handled only by a custom xdg-open, $BROWSER or mailcap entry work.
TEST_F(PlatformUtilLinuxTest, HostUsesXdgOpenWithoutPortal) {
  base::nix::ScopedAppSandboxOverrideForTesting sandbox(
      base::nix::AppSandbox::kNone);

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath temp_file = temp_dir.GetPath().AppendASCII("sample.txt");
  ASSERT_TRUE(base::WriteFile(temp_file, "hello"));
  const GURL file_url = net::FilePathToFileURL(temp_file);

  OpenExternal(GURL("custom-app://item/42?mode=test"));
  OpenExternal(GURL("https://example.com"));
  OpenExternal(GURL("mailto:dev@example.com"));
  OpenExternal(file_url);
  ASSERT_TRUE(
      base::test::RunUntil([&] { return launched_commands_.size() == 4u; }));

  EXPECT_EQ(dbus_check_calls_, 0);
  EXPECT_THAT(portal_calls_, IsEmpty());
  EXPECT_THAT(launched_commands_,
              ElementsAre(LaunchedCommand{"xdg-open", base::FilePath("/"),
                                          "custom-app://item/42?mode=test"},
                          LaunchedCommand{"xdg-open", base::FilePath("/"),
                                          "https://example.com/"},
                          LaunchedCommand{"xdg-email", base::FilePath("/"),
                                          "mailto:dev@example.com"},
                          LaunchedCommand{"xdg-open", base::FilePath("/"),
                                          file_url.spec()}));
}

// Inside Flatpak and Snap sandboxes, OpenExternal() uses the OpenURI portal.
// User cancellation does not fall back to xdg-open; other portal errors do.
TEST_F(PlatformUtilLinuxTest, SandboxedUsesOpenUriPortal) {
  int expected_removed = 0;

  for (auto sandbox_type :
       {base::nix::AppSandbox::kFlatpak, base::nix::AppSandbox::kSnap}) {
    base::nix::ScopedAppSandboxOverrideForTesting sandbox(sandbox_type);
    portal_calls_.clear();
    launched_commands_.clear();

    OpenExternal(GURL("custom-app://item/42"));
    ASSERT_TRUE(
        base::test::RunUntil([&] { return portal_calls_.size() == 1u; }));
    EXPECT_THAT(portal_calls_,
                ElementsAre(PortalCall{"OpenURI", "custom-app://item/42"}));

    // User cancellation (response = 1) does not fall back to xdg-open.
    EmitPortalResponse(1);
    ++expected_removed;
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return removed_request_proxies_ == expected_removed; }));
    EXPECT_THAT(launched_commands_, IsEmpty());

    // Other portal errors (response = 2) fall back to xdg-open.
    OpenExternal(GURL("custom-app://item/99"));
    ASSERT_TRUE(
        base::test::RunUntil([&] { return portal_calls_.size() == 2u; }));
    EmitPortalResponse(2);
    ++expected_removed;
    ASSERT_TRUE(base::test::RunUntil([&] {
      return removed_request_proxies_ == expected_removed &&
             launched_commands_.size() == 1u;
    }));
    EXPECT_THAT(launched_commands_,
                ElementsAre(LaunchedCommand{"xdg-open", base::FilePath("/"),
                                            "custom-app://item/99"}));
  }
}

// Inside a sandbox, file:// URLs use the portal's OpenFile method.
TEST_F(PlatformUtilLinuxTest, SandboxedUsesOpenFilePortalForFileUrls) {
  base::nix::ScopedAppSandboxOverrideForTesting sandbox(
      base::nix::AppSandbox::kFlatpak);

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath temp_file = temp_dir.GetPath().AppendASCII("sample.txt");
  ASSERT_TRUE(base::WriteFile(temp_file, "hello"));

  OpenExternal(net::FilePathToFileURL(temp_file));
  ASSERT_TRUE(base::test::RunUntil([&] { return portal_calls_.size() == 1u; }));

  EXPECT_THAT(portal_calls_, ElementsAre(PortalCall{"OpenFile", ""}));
  EmitPortalResponse(0);
  ASSERT_TRUE(
      base::test::RunUntil([&] { return removed_request_proxies_ == 1; }));
  EXPECT_THAT(launched_commands_, IsEmpty());
}

// ShowItemInFolder() queries OpenURI via RequestXdgDesktopPortal(), using
// OpenDirectory when version >= 3 and falling back to FileManager1 on older
// versions.
TEST_F(PlatformUtilLinuxTest, ShowItemInFolderChecksOpenUriVersion) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath temp_file = temp_dir.GetPath().AppendASCII("sample.txt");
  ASSERT_TRUE(base::WriteFile(temp_file, "hello"));

  open_uri_version_ = 3;
  ShowItemInFolder(nullptr, temp_file);
  ASSERT_TRUE(base::test::RunUntil([&] { return portal_calls_.size() == 1u; }));
  EXPECT_EQ(version_queries_, 1);
  EXPECT_THAT(portal_calls_, ElementsAre(PortalCall{"OpenDirectory", ""}));
  EmitPortalResponse(0);
  ASSERT_TRUE(
      base::test::RunUntil([&] { return removed_request_proxies_ == 1; }));

  // Version 2 lacks OpenDirectory, so fall back to
  // org.freedesktop.FileManager1.
  dbus_xdg::SetPortalStateForTesting(dbus_xdg::PortalRegistrarState::kIdle);
  portal_calls_.clear();
  open_uri_version_ = 2;
  file_manager_available_ = true;
  ShowItemInFolder(nullptr, temp_file);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return file_manager_show_items_calls_ == 1; }));
  EXPECT_THAT(portal_calls_, IsEmpty());
}

// OpenItem() uses OpenURI.OpenFile for files and folders when sandboxed, and
// xdg-open directly on unsandboxed host installs. xdg-open always runs in a
// fixed directory rather than the one that contains the item.
TEST_F(PlatformUtilLinuxTest, OpenItemUsesOpenFilePortalWhenSandboxed) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath temp_file = temp_dir.GetPath().AppendASCII("sample.txt");
  ASSERT_TRUE(base::WriteFile(temp_file, "hello"));
  const std::string folder_arg =
      temp_dir.GetPath().AsEndingWithSeparator().value();

  {
    base::nix::ScopedAppSandboxOverrideForTesting sandbox(
        base::nix::AppSandbox::kNone);
    OpenItem(nullptr, temp_file, OPEN_FILE, OpenOperationCallback());
    OpenItem(nullptr, temp_dir.GetPath(), OPEN_FOLDER, OpenOperationCallback());
    ASSERT_TRUE(
        base::test::RunUntil([&] { return launched_commands_.size() == 2u; }));
    EXPECT_THAT(portal_calls_, IsEmpty());
    EXPECT_THAT(
        launched_commands_,
        UnorderedElementsAre(
            LaunchedCommand{"xdg-open", base::FilePath("/"), temp_file.value()},
            LaunchedCommand{"xdg-open", base::FilePath("/"), folder_arg}));
  }

  launched_commands_.clear();
  base::nix::ScopedAppSandboxOverrideForTesting sandbox(
      base::nix::AppSandbox::kFlatpak);

  OpenItem(nullptr, temp_file, OPEN_FILE, OpenOperationCallback());
  ASSERT_TRUE(base::test::RunUntil([&] { return portal_calls_.size() == 1u; }));
  EXPECT_THAT(portal_calls_, ElementsAre(PortalCall{"OpenFile", ""}));
  EmitPortalResponse(1);
  ASSERT_TRUE(
      base::test::RunUntil([&] { return removed_request_proxies_ == 1; }));
  EXPECT_THAT(launched_commands_, IsEmpty());

  OpenItem(nullptr, temp_dir.GetPath(), OPEN_FOLDER, OpenOperationCallback());
  ASSERT_TRUE(base::test::RunUntil([&] { return portal_calls_.size() == 2u; }));
  EXPECT_EQ(portal_calls_[1].method, "OpenFile");
  EmitPortalResponse(2);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return removed_request_proxies_ == 2 && launched_commands_.size() == 1u;
  }));
  EXPECT_THAT(launched_commands_,
              ElementsAre(LaunchedCommand{"xdg-open", base::FilePath("/"),
                                          folder_arg}));
}

// xdg-open doesn't run if a folder is replaced by a file after OpenItem()
// verified it.
TEST_F(PlatformUtilLinuxTest, OpenFolderReplacedByFileIsNotLaunched) {
  base::nix::ScopedAppSandboxOverrideForTesting sandbox(
      base::nix::AppSandbox::kNone);
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath fifo = temp_dir.GetPath().AppendASCII("fifo");
  const base::FilePath replaced = temp_dir.GetPath().AppendASCII("replaced");
  const base::FilePath folder = temp_dir.GetPath().AppendASCII("folder");
  ASSERT_TRUE(base::CreateDirectory(replaced));
  ASSERT_TRUE(base::CreateDirectory(folder));
  ASSERT_EQ(mkfifo(fifo.value().c_str(), 0600), 0);

  // Run a stub xdg-open that writes its argument to the FIFO.
  const base::FilePath xdg_open = temp_dir.GetPath().AppendASCII("xdg-open");
  ASSERT_TRUE(base::WriteFile(
      xdg_open,
      base::StrCat({"#!/bin/sh\necho \"$1\" >> '", fifo.value(), "'\n"})));
  ASSERT_TRUE(base::SetPosixFilePermissions(xdg_open, 0755));
  base::ScopedEnvironmentVariableOverride path("PATH",
                                               temp_dir.GetPath().value());
  SetPortalHooksForTesting(nullptr, {});

  // The activation token is requested between the verification and the launch.
  int launches = 0;
  base::nix::SetXdgActivationTokenCreator(base::BindLambdaForTesting(
      [&](base::nix::XdgActivationTokenCallback callback) {
        if (++launches == 1) {
          EXPECT_TRUE(base::DeleteFile(replaced));
          EXPECT_TRUE(base::WriteFile(replaced, "file"));
        }
        std::move(callback).Run(std::string());
      }));
  absl::Cleanup reset_token_creator = [] {
    base::nix::SetXdgActivationTokenCreator({});
  };

  OpenItem(nullptr, replaced, OPEN_FOLDER, OpenOperationCallback());
  ASSERT_TRUE(base::test::RunUntil([&] { return launches == 1; }));

  // A folder that is still there opens, and is the only one that does.
  OpenItem(nullptr, folder, OPEN_FOLDER, OpenOperationCallback());
  ASSERT_TRUE(base::test::RunUntil([&] { return launches == 2; }));
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(fifo, &contents));
  EXPECT_EQ(contents, folder.AsEndingWithSeparator().value() + "\n");
}

// Inside a sandbox, DefaultSchemeClientWorker queries OpenURI.SchemeSupported
// (v5+) to avoid returning u"xdg-open" for unhandled schemes.
TEST_F(PlatformUtilLinuxTest,
       DefaultSchemeClientWorkerUsesSchemeSupportedWhenSandboxed) {
  base::ScopedTempDir empty_bin_dir;
  ASSERT_TRUE(empty_bin_dir.CreateUniqueTempDir());
  base::ScopedEnvironmentVariableOverride empty_path(
      "PATH", empty_bin_dir.GetPath().value());
  base::nix::ScopedAppSandboxOverrideForTesting sandbox(
      base::nix::AppSandbox::kFlatpak);

  open_uri_version_ = 5;
  supported_schemes_ = {"supported-app"};

  auto check_scheme = [](const GURL& url) {
    base::test::TestFuture<shell_integration::DefaultWebClientState,
                           const std::u16string&>
        future;
    auto worker =
        base::MakeRefCounted<shell_integration::DefaultSchemeClientWorker>(url);
    worker->StartCheckIsDefaultAndGetDefaultClientName(future.GetCallback());
    return std::get<1>(future.Take());
  };

  EXPECT_EQ(u"", check_scheme(GURL("missing-app://item/1")));
  EXPECT_EQ(u"xdg-open", check_scheme(GURL("supported-app://item/1")));
  EXPECT_THAT(scheme_supported_calls_,
              ElementsAre("missing-app", "supported-app"));

  // Older portals (< v5) lack SchemeSupported and keep the u"xdg-open"
  // fallback.
  dbus_xdg::SetPortalStateForTesting(dbus_xdg::PortalRegistrarState::kIdle);
  scheme_supported_calls_.clear();
  open_uri_version_ = 4;
  EXPECT_EQ(u"xdg-open", check_scheme(GURL("missing-app://item/1")));
  EXPECT_THAT(scheme_supported_calls_, IsEmpty());
}

}  // namespace

}  // namespace platform_util
