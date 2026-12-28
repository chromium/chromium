// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/installer/win/setup/registry_work_items.h"

#include <windows.h>

#include <aclapi.h>

#include <array>
#include <optional>
#include <string>
#include <utility>

#include "base/files/file_path.h"
#include "base/files/scoped_temp_dir.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/test_reg_util_win.h"
#include "base/version.h"
#include "base/win/registry.h"
#include "base/win/scoped_localalloc.h"
#include "base/win/win_util.h"
#include "remoting/base/registry_test_helper_win.h"
#include "remoting/base/version.h"
#include "remoting/host/installer/win/setup/installer_constants.h"
#include "remoting/host/installer/win/setup/native_messaging_entries.h"
#include "remoting/host/installer/win/setup/registry_util.h"
#include "remoting/host/win/chromoting_lib.h"
#include "remoting/host/win/core_resource.h"
#include "remoting/host/win/security_descriptor.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting::installer {

namespace {

inline constexpr wchar_t kEventLogKeyPath[] =
    L"SYSTEM\\CurrentControlSet\\Services\\EventLog\\Application\\chromoting";
inline constexpr wchar_t kSecurityKeyPath[] = L"SOFTWARE\\Google\\SecurityKey";
inline constexpr wchar_t kRegisteredApplicationsKeyPath[] =
    L"SOFTWARE\\RegisteredApplications";

}  // namespace

class RegistryWorkItemsTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_NO_FATAL_FAILURE(
        registry_override_manager_.OverrideRegistry(HKEY_LOCAL_MACHINE));
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    install_dir_ = temp_dir_.GetPath().Append(L"install");
  }

  bool RegisterHostEntries() {
    HostRegistryWorkItem item(install_dir_);
    return item.Do();
  }

  void UnregisterHostEntries() {
    UnregisterRegistryWorkItem item;
    EXPECT_TRUE(item.Do());
  }

  registry_util::RegistryOverrideManager registry_override_manager_;
  base::ScopedTempDir temp_dir_;
  base::FilePath install_dir_;
};

TEST_F(RegistryWorkItemsTest, RegisterNativeMessagingHosts) {
  ASSERT_TRUE(RegisterHostEntries());

  for (const auto& entry : kNativeMessagingEntries) {
    std::wstring key_path =
        base::StrCat({entry.registry_parent_path, L"\\", entry.host_name});
    std::wstring expected_manifest =
        install_dir_.Append(entry.manifest_file_name).value();
    for (REGSAM view : kBothRegistryViews) {
      EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(key_path, nullptr, view),
                expected_manifest)
          << "Mismatch for key: " << key_path << " (view=" << view << ")";
    }
  }
}

TEST_F(RegistryWorkItemsTest, UnregisterNativeMessagingHosts) {
  ASSERT_TRUE(RegisterHostEntries());

  UnregisterHostEntries();

  for (const auto& entry : kNativeMessagingEntries) {
    std::wstring key_path =
        base::StrCat({entry.registry_parent_path, L"\\", entry.host_name});
    for (REGSAM view : kBothRegistryViews) {
      EXPECT_FALSE(RegistryTestHelperWin::KeyExists(key_path, view))
          << "Key was not unregistered: " << key_path << " (view=" << view
          << ")";
    }
  }
}

TEST_F(RegistryWorkItemsTest, RegisterEventLogSource) {
  ASSERT_TRUE(RegisterHostEntries());

  std::wstring expected_core_dll = install_dir_.Append(kCoreBinaryName).value();
  constexpr DWORD kExpectedTypes =
      EVENTLOG_ERROR_TYPE | EVENTLOG_WARNING_TYPE | EVENTLOG_INFORMATION_TYPE;

  EXPECT_EQ(
      RegistryTestHelperWin::ReadDwordValue(kEventLogKeyPath, L"CategoryCount"),
      1u);
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(kEventLogKeyPath,
                                                   L"CategoryMessageFile"),
            expected_core_dll);
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(kEventLogKeyPath,
                                                   L"EventMessageFile"),
            expected_core_dll);
  EXPECT_EQ(RegistryTestHelperWin::ReadDwordValue(kEventLogKeyPath,
                                                  L"TypesSupported"),
            kExpectedTypes);
}

TEST_F(RegistryWorkItemsTest, UnregisterEventLogSource) {
  ASSERT_TRUE(RegisterHostEntries());

  UnregisterHostEntries();

  EXPECT_FALSE(RegistryTestHelperWin::KeyExists(kEventLogKeyPath));
}

TEST_F(RegistryWorkItemsTest, RegisterSecurityKey) {
  ASSERT_TRUE(RegisterHostEntries());

  for (REGSAM view : kBothRegistryViews) {
    EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                  kSecurityKeyPath, L"RemoteSecurityKeyPath", view),
              install_dir_.Append(kRemoteSecurityKeyBinaryName).value())
        << "view=" << view;
  }
}

TEST_F(RegistryWorkItemsTest, UnregisterSecurityKeyWhenEmpty) {
  ASSERT_TRUE(RegisterHostEntries());

  UnregisterHostEntries();

  for (REGSAM view : kBothRegistryViews) {
    EXPECT_FALSE(RegistryTestHelperWin::KeyExists(kSecurityKeyPath, view))
        << "view=" << view;
  }
}

TEST_F(RegistryWorkItemsTest, UnregisterPreservesNonEmptySecurityKey) {
  ASSERT_TRUE(RegisterHostEntries());
  {
    base::win::RegKey security_key(HKEY_LOCAL_MACHINE, kSecurityKeyPath,
                                   KEY_SET_VALUE);
    ASSERT_TRUE(security_key.Valid());
    ASSERT_EQ(security_key.WriteValue(L"OtherValue", L"keep_me"),
              ERROR_SUCCESS);
  }

  UnregisterHostEntries();

  EXPECT_TRUE(RegistryTestHelperWin::KeyExists(kSecurityKeyPath));
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(kSecurityKeyPath,
                                                   L"RemoteSecurityKeyPath"),
            std::nullopt);
  EXPECT_EQ(
      RegistryTestHelperWin::ReadStringValue(kSecurityKeyPath, L"OtherValue"),
      L"keep_me");
}

TEST_F(RegistryWorkItemsTest, UnregisterPreservesSecurityKeyWithSubkey) {
  ASSERT_TRUE(RegisterHostEntries());
  std::wstring subkey_path =
      base::StrCat({kSecurityKeyPath, L"\\CustomSubKey"});
  {
    base::win::RegKey subkey;
    ASSERT_EQ(subkey.Create(HKEY_LOCAL_MACHINE, subkey_path.c_str(), KEY_WRITE),
              ERROR_SUCCESS);
  }

  UnregisterHostEntries();

  EXPECT_TRUE(RegistryTestHelperWin::KeyExists(kSecurityKeyPath));
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(kSecurityKeyPath,
                                                   L"RemoteSecurityKeyPath"),
            std::nullopt);
  EXPECT_TRUE(RegistryTestHelperWin::KeyExists(subkey_path));
}

TEST_F(RegistryWorkItemsTest, RegisterUrlForwarder) {
  ASSERT_TRUE(RegisterHostEntries());

  std::wstring core_dll_path = install_dir_.Append(kCoreBinaryName).value();
  std::wstring open_url_exe_path =
      install_dir_.Append(kRemoteOpenUrlBinaryName).value();
  std::wstring expected_name_res =
      base::StrCat({L"@", core_dll_path, L",-",
                    base::NumberToWString(IDS_URL_FORWARDER_NAME)});
  std::wstring expected_desc_res =
      base::StrCat({L"@", core_dll_path, L",-",
                    base::NumberToWString(IDS_URL_FORWARDER_DESCRIPTION)});
  std::wstring expected_icon_res = base::StrCat(
      {core_dll_path, L",-", base::NumberToWString(IDI_CHROME_REMOTE_DESKTOP)});
  std::wstring expected_open_cmd =
      base::StrCat({L"\"", open_url_exe_path, L"\" \"%1\""});

  std::wstring prog_id_base =
      base::StrCat({L"SOFTWARE\\Classes\\", kUrlForwarderProgId});
  std::wstring prog_id_app = base::StrCat({prog_id_base, L"\\Application"});
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(prog_id_app,
                                                   L"ApplicationCompany"),
            kManufacturer);
  EXPECT_EQ(
      RegistryTestHelperWin::ReadStringValue(prog_id_app, L"ApplicationName"),
      expected_name_res);
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(prog_id_app,
                                                   L"ApplicationDescription"),
            expected_desc_res);
  EXPECT_EQ(
      RegistryTestHelperWin::ReadStringValue(prog_id_app, L"ApplicationIcon"),
      expected_icon_res);

  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                base::StrCat({prog_id_base, L"\\DefaultIcon"})),
            expected_icon_res);
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                base::StrCat({prog_id_base, L"\\shell\\open\\command"})),
            expected_open_cmd);

  std::wstring capabilities_path = base::StrCat(
      {L"SOFTWARE\\", kChromotingKeyPath, L"\\UrlForwarder\\Capabilities"});
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(capabilities_path,
                                                   L"ApplicationDescription"),
            expected_desc_res);

  std::wstring assoc_path =
      base::StrCat({capabilities_path, L"\\URLAssociations"});
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(assoc_path, L"http"),
            kUrlForwarderProgId);
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(assoc_path, L"https"),
            kUrlForwarderProgId);
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(assoc_path, L"mailto"),
            kUrlForwarderProgId);

  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                kRegisteredApplicationsKeyPath, kUrlForwarderName),
            capabilities_path);
}

TEST_F(RegistryWorkItemsTest, UnregisterUrlForwarder) {
  ASSERT_TRUE(RegisterHostEntries());
  {
    base::win::RegKey reg_apps_key(
        HKEY_LOCAL_MACHINE, kRegisteredApplicationsKeyPath, KEY_SET_VALUE);
    ASSERT_TRUE(reg_apps_key.Valid());
    ASSERT_EQ(
        reg_apps_key.WriteValue(L"OtherApp", L"SOFTWARE\\Other\\Capabilities"),
        ERROR_SUCCESS);
  }

  UnregisterHostEntries();

  EXPECT_FALSE(RegistryTestHelperWin::KeyExists(
      base::StrCat({L"SOFTWARE\\Classes\\", kUrlForwarderProgId})));
  EXPECT_FALSE(RegistryTestHelperWin::KeyExists(base::StrCat(
      {L"SOFTWARE\\", kChromotingKeyPath, L"\\UrlForwarder\\Capabilities"})));
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                kRegisteredApplicationsKeyPath, kUrlForwarderName),
            std::nullopt);
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                kRegisteredApplicationsKeyPath, L"OtherApp"),
            L"SOFTWARE\\Other\\Capabilities");
}

TEST_F(RegistryWorkItemsTest, RegisterComServer) {
  ASSERT_TRUE(RegisterHostEntries());

  std::wstring core_dll_path = install_dir_.Append(kCoreBinaryName).value();
  std::wstring curtain_exe_path =
      install_dir_.Append(kCurtainBinaryName).value();
  std::wstring expected_local_server_cmd =
      base::StrCat({L"\"", curtain_exe_path, L"\" --type=rdp_desktop_session"});

  // Verify AppId and binary security descriptors.
  std::wstring app_id_path =
      base::StrCat({L"SOFTWARE\\Classes\\AppId\\", kRdpAppId});
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(app_id_path),
            L"ChromotingRdpDesktopSession");
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(app_id_path, L"RunAs"),
            L"NT AUTHORITY\\LocalService");

  ScopedSd expected_sd = ConvertSddlToSd(kRdpDesktopSessionComPermissionsSddl);
  ASSERT_TRUE(expected_sd);
  std::optional<std::wstring> expected_sddl =
      RegistryTestHelperWin::SdToSddl(expected_sd.get());
  ASSERT_TRUE(expected_sddl.has_value());
  EXPECT_EQ(RegistryTestHelperWin::ReadBinarySdAsSddl(app_id_path,
                                                      L"AccessPermission"),
            expected_sddl);
  EXPECT_EQ(RegistryTestHelperWin::ReadBinarySdAsSddl(app_id_path,
                                                      L"LaunchPermission"),
            expected_sddl);

  // Verify RdpDesktopSession CLSID.
  std::wstring rdp_clsid = base::win::WStringFromGUID(CLSID_RdpDesktopSession);
  std::wstring clsid_base =
      base::StrCat({L"SOFTWARE\\Classes\\CLSID\\", rdp_clsid});
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(clsid_base),
            L"RdpDesktopSession Class");
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(clsid_base, L"AppID"),
            kRdpAppId);
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                base::StrCat({clsid_base, L"\\LocalServer32"})),
            expected_local_server_cmd);
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                base::StrCat({clsid_base, L"\\TypeLib"})),
            kChromotingTypeLibId);

  // Verify PSFactory CLSIDs.
  for (const auto& [ps_clsid, ps_name] :
       std::to_array<std::pair<const wchar_t*, const wchar_t*>>({
           {kIRdpDesktopSessionId, L"IRdpDesktopSession PSFactory"},
           {kIRdpDesktopSessionEventHandlerId,
            L"IRdpDesktopSessionEventHandler PSFactory"},
       })) {
    std::wstring ps_path =
        base::StrCat({L"SOFTWARE\\Classes\\CLSID\\", ps_clsid});
    EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(ps_path), ps_name);
    EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                  base::StrCat({ps_path, L"\\InprocServer32"})),
              core_dll_path);
  }

  // Verify Interfaces.
  for (const wchar_t* iid : {kIDaemonControlId, kIDaemonControl2Id}) {
    std::wstring iface_path =
        base::StrCat({L"SOFTWARE\\Classes\\Interface\\", iid});
    EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                  base::StrCat({iface_path, L"\\ProxyStubClsid32"})),
              kUniversalMarshalerClsid);
    EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                  base::StrCat({iface_path, L"\\TypeLib"})),
              kChromotingTypeLibId);
  }

  std::wstring rdp_iface_path =
      base::StrCat({L"SOFTWARE\\Classes\\Interface\\", kIRdpDesktopSessionId});
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(rdp_iface_path),
            L"IRdpDesktopSession");
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                base::StrCat({rdp_iface_path, L"\\ProxyStubClsid32"})),
            kIRdpDesktopSessionId);
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                base::StrCat({rdp_iface_path, L"\\TypeLib"})),
            kChromotingTypeLibId);

  std::wstring handler_iface_path = base::StrCat(
      {L"SOFTWARE\\Classes\\Interface\\", kIRdpDesktopSessionEventHandlerId});
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(handler_iface_path),
            L"IRdpDesktopSessionEventHandler");
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                base::StrCat({handler_iface_path, L"\\ProxyStubClsid32"})),
            kIRdpDesktopSessionEventHandlerId);
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                base::StrCat({handler_iface_path, L"\\TypeLib"})),
            kChromotingTypeLibId);

  // Verify TypeLib.
  std::wstring typelib_v1 = base::StrCat(
      {L"SOFTWARE\\Classes\\TypeLib\\", kChromotingTypeLibId, L"\\1.0"});
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(typelib_v1),
            L"Chromoting 1.0 Type Library");
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                base::StrCat({typelib_v1, L"\\0\\win32"})),
            core_dll_path);
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                base::StrCat({typelib_v1, L"\\0\\win64"})),
            core_dll_path);
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                base::StrCat({typelib_v1, L"\\FLAGS"})),
            L"0");
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                base::StrCat({typelib_v1, L"\\HELPDIR"})),
            install_dir_.value());
}

TEST_F(RegistryWorkItemsTest, UnregisterComServer) {
  ASSERT_TRUE(RegisterHostEntries());

  UnregisterHostEntries();

  EXPECT_FALSE(RegistryTestHelperWin::KeyExists(
      base::StrCat({L"SOFTWARE\\Classes\\AppId\\", kRdpAppId})));
  std::wstring rdp_clsid = base::win::WStringFromGUID(CLSID_RdpDesktopSession);
  EXPECT_FALSE(RegistryTestHelperWin::KeyExists(
      base::StrCat({L"SOFTWARE\\Classes\\CLSID\\", rdp_clsid})));
  for (const wchar_t* clsid :
       {kIRdpDesktopSessionId, kIRdpDesktopSessionEventHandlerId}) {
    EXPECT_FALSE(RegistryTestHelperWin::KeyExists(
        base::StrCat({L"SOFTWARE\\Classes\\CLSID\\", clsid})));
  }
  for (const wchar_t* iid :
       {kIDaemonControlId, kIDaemonControl2Id, kIRdpDesktopSessionId,
        kIRdpDesktopSessionEventHandlerId}) {
    EXPECT_FALSE(RegistryTestHelperWin::KeyExists(
        base::StrCat({L"SOFTWARE\\Classes\\Interface\\", iid})));
  }
  EXPECT_FALSE(RegistryTestHelperWin::KeyExists(
      base::StrCat({L"SOFTWARE\\Classes\\TypeLib\\", kChromotingTypeLibId})));
}

TEST_F(RegistryWorkItemsTest, RegisterHostConfigAndLoggingKeys) {
  ASSERT_TRUE(RegisterHostEntries());

  std::wstring base_key = base::StrCat({L"SOFTWARE\\", kChromotingKeyPath});
  EXPECT_TRUE(RegistryTestHelperWin::KeyExists(
      base::StrCat({base_key, L"\\paired-clients\\clients"})));
  EXPECT_TRUE(
      RegistryTestHelperWin::KeyExists(base::StrCat({base_key, L"\\logging"})));

  std::wstring secrets_path =
      base::StrCat({base_key, L"\\paired-clients\\secrets"});
  base::win::RegKey secrets_key(HKEY_LOCAL_MACHINE, secrets_path.c_str(),
                                KEY_READ | READ_CONTROL);
  ASSERT_TRUE(secrets_key.Valid());

  PSECURITY_DESCRIPTOR raw_sd = nullptr;
  PACL dacl = nullptr;
  ASSERT_EQ(::GetSecurityInfo(secrets_key.Handle(), SE_REGISTRY_KEY,
                              DACL_SECURITY_INFORMATION,
                              /*ppsidOwner=*/nullptr, /*ppsidGroup=*/nullptr,
                              &dacl, /*ppSacl=*/nullptr, &raw_sd),
            static_cast<DWORD>(ERROR_SUCCESS));
  base::win::ScopedLocalAlloc scoped_sd = base::win::TakeLocalAlloc(raw_sd);
  ASSERT_NE(dacl, nullptr);

  SECURITY_DESCRIPTOR_CONTROL control = 0;
  DWORD revision = 0;
  ASSERT_TRUE(
      ::GetSecurityDescriptorControl(scoped_sd.get(), &control, &revision));
  EXPECT_NE(control & SE_DACL_PROTECTED, 0);
}

TEST_F(RegistryWorkItemsTest, UnregisterHostConfigAndLoggingKeys) {
  ASSERT_TRUE(RegisterHostEntries());

  UnregisterHostEntries();

  std::wstring base_key = base::StrCat({L"SOFTWARE\\", kChromotingKeyPath});
  EXPECT_FALSE(RegistryTestHelperWin::KeyExists(
      base::StrCat({base_key, L"\\paired-clients\\secrets"})));
  EXPECT_FALSE(RegistryTestHelperWin::KeyExists(
      base::StrCat({base_key, L"\\paired-clients\\clients"})));
  EXPECT_FALSE(
      RegistryTestHelperWin::KeyExists(base::StrCat({base_key, L"\\logging"})));
  EXPECT_FALSE(RegistryTestHelperWin::KeyExists(base_key));
}

TEST_F(RegistryWorkItemsTest, RegisterUninstallEntry) {
  ASSERT_TRUE(RegisterHostEntries());

  std::wstring key_path =
      base::StrCat({kUninstallRegistryKeyPath, L"\\", kProductName});
  std::wstring setup_exe_path = install_dir_.Append(kSetupBinaryName).value();
  std::wstring expected_uninstall_cmd =
      base::StrCat({L"\"", setup_exe_path, L"\" --uninstall"});
  std::wstring expected_icon = base::StrCat({setup_exe_path, L",0"});
  std::wstring expected_version = base::UTF8ToWide(REMOTING_VERSION_STRING);

  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(key_path, L"DisplayName"),
            kProductName);
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(key_path, L"DisplayVersion"),
            expected_version);
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(key_path, L"Publisher"),
            kManufacturer);
  EXPECT_EQ(
      RegistryTestHelperWin::ReadStringValue(key_path, L"InstallLocation"),
      install_dir_.value());
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(key_path, L"DisplayIcon"),
            expected_icon);
  EXPECT_EQ(
      RegistryTestHelperWin::ReadStringValue(key_path, L"UninstallString"),
      expected_uninstall_cmd);
  EXPECT_EQ(
      RegistryTestHelperWin::ReadStringValue(key_path, L"QuietUninstallString"),
      expected_uninstall_cmd);
  EXPECT_EQ(RegistryTestHelperWin::ReadDwordValue(key_path, L"NoModify"), 1u);
  EXPECT_EQ(RegistryTestHelperWin::ReadDwordValue(key_path, L"NoRepair"), 1u);

  base::Version version(REMOTING_VERSION_STRING);
  ASSERT_TRUE(version.IsValid());
  ASSERT_GE(version.components().size(), 2u);
  EXPECT_EQ(RegistryTestHelperWin::ReadDwordValue(key_path, L"VersionMajor"),
            static_cast<DWORD>(version.components()[0]));
  EXPECT_EQ(RegistryTestHelperWin::ReadDwordValue(key_path, L"VersionMinor"),
            static_cast<DWORD>(version.components()[1]));
}

TEST_F(RegistryWorkItemsTest, UnregisterUninstallEntry) {
  ASSERT_TRUE(RegisterHostEntries());

  std::wstring key_path =
      base::StrCat({kUninstallRegistryKeyPath, L"\\", kProductName});
  ASSERT_TRUE(RegistryTestHelperWin::KeyExists(key_path));

  UnregisterHostEntries();

  EXPECT_FALSE(RegistryTestHelperWin::KeyExists(key_path));
}

TEST_F(RegistryWorkItemsTest, RegisterAndUnregisterOmahaClientWhenEnabled) {
  HostRegistryWorkItem register_item(install_dir_);
  register_item.set_register_omaha_client_for_testing(true);
  ASSERT_TRUE(register_item.Do());

  std::wstring omaha_path =
      base::StrCat({L"SOFTWARE\\Google\\Update\\Clients\\", kOmahaAppId});
  std::wstring expected_version = base::UTF8ToWide(REMOTING_VERSION_STRING);
  for (REGSAM view : kBothRegistryViews) {
    EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(omaha_path, L"pv", view),
              expected_version);
    EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(omaha_path, L"name", view),
              kProductName);
  }

  UnregisterRegistryWorkItem unregister_item;
  unregister_item.set_unregister_omaha_client_for_testing(true);
  ASSERT_TRUE(unregister_item.Do());

  for (REGSAM view : kBothRegistryViews) {
    EXPECT_FALSE(RegistryTestHelperWin::KeyExists(omaha_path, view));
  }
}

TEST_F(RegistryWorkItemsTest, OmahaClientSkippedWhenDisabled) {
  HostRegistryWorkItem register_item(install_dir_);
  register_item.set_register_omaha_client_for_testing(false);
  ASSERT_TRUE(register_item.Do());

  std::wstring omaha_path =
      base::StrCat({L"SOFTWARE\\Google\\Update\\Clients\\", kOmahaAppId});
  for (REGSAM view : kBothRegistryViews) {
    EXPECT_FALSE(RegistryTestHelperWin::KeyExists(omaha_path, view));
  }

  // Verify disabled unregistration leaves any pre-existing Omaha key intact.
  for (REGSAM view : kBothRegistryViews) {
    base::win::RegKey key(HKEY_LOCAL_MACHINE, omaha_path.c_str(),
                          KEY_CREATE_SUB_KEY | KEY_SET_VALUE | view);
    ASSERT_TRUE(key.Valid());
  }
  UnregisterRegistryWorkItem unregister_item;
  unregister_item.set_unregister_omaha_client_for_testing(false);
  ASSERT_TRUE(unregister_item.Do());

  for (REGSAM view : kBothRegistryViews) {
    EXPECT_TRUE(RegistryTestHelperWin::KeyExists(omaha_path, view));
  }
}

#if defined(OFFICIAL_BUILD)
TEST_F(RegistryWorkItemsTest,
       DefaultRegistersAndUnregistersOmahaClientOnOfficialBuild) {
  ASSERT_TRUE(RegisterHostEntries());

  std::wstring omaha_path =
      base::StrCat({L"SOFTWARE\\Google\\Update\\Clients\\", kOmahaAppId});
  for (REGSAM view : kBothRegistryViews) {
    EXPECT_TRUE(RegistryTestHelperWin::KeyExists(omaha_path, view));
  }

  UnregisterHostEntries();

  for (REGSAM view : kBothRegistryViews) {
    EXPECT_FALSE(RegistryTestHelperWin::KeyExists(omaha_path, view));
  }
}
#else
TEST_F(RegistryWorkItemsTest, DefaultSkipsOmahaClientOnNonOfficialBuild) {
  ASSERT_TRUE(RegisterHostEntries());

  std::wstring omaha_path =
      base::StrCat({L"SOFTWARE\\Google\\Update\\Clients\\", kOmahaAppId});
  for (REGSAM view : kBothRegistryViews) {
    EXPECT_FALSE(RegistryTestHelperWin::KeyExists(omaha_path, view));
  }

  for (REGSAM view : kBothRegistryViews) {
    base::win::RegKey key(HKEY_LOCAL_MACHINE, omaha_path.c_str(),
                          KEY_CREATE_SUB_KEY | KEY_SET_VALUE | view);
    ASSERT_TRUE(key.Valid());
  }
  UnregisterHostEntries();

  for (REGSAM view : kBothRegistryViews) {
    EXPECT_TRUE(RegistryTestHelperWin::KeyExists(omaha_path, view));
  }
}
#endif

TEST_F(RegistryWorkItemsTest, UnregisterWhenNotRegisteredIsNoOp) {
  UnregisterHostEntries();

  EXPECT_FALSE(RegistryTestHelperWin::KeyExists(
      base::StrCat({L"SOFTWARE\\", kChromotingKeyPath})));
  EXPECT_FALSE(RegistryTestHelperWin::KeyExists(kEventLogKeyPath));
}

TEST_F(RegistryWorkItemsTest, HostRegistryWorkItem_SuccessAndRollback) {
  HostRegistryWorkItem item(install_dir_);

  EXPECT_TRUE(item.Do());

  std::wstring chromoting_key =
      base::StrCat({L"SOFTWARE\\", kChromotingKeyPath});
  std::wstring uninstall_key =
      base::StrCat({kUninstallRegistryKeyPath, L"\\", kProductName});
  EXPECT_TRUE(RegistryTestHelperWin::KeyExists(chromoting_key));
  EXPECT_TRUE(RegistryTestHelperWin::KeyExists(uninstall_key));
  for (const auto& entry : kNativeMessagingEntries) {
    std::wstring key_path =
        base::StrCat({entry.registry_parent_path, L"\\", entry.host_name});
    for (REGSAM view : kBothRegistryViews) {
      EXPECT_TRUE(RegistryTestHelperWin::KeyExists(key_path, view));
    }
  }

  item.Rollback();

  EXPECT_FALSE(RegistryTestHelperWin::KeyExists(chromoting_key));
  EXPECT_FALSE(RegistryTestHelperWin::KeyExists(uninstall_key));
  for (const auto& entry : kNativeMessagingEntries) {
    std::wstring key_path =
        base::StrCat({entry.registry_parent_path, L"\\", entry.host_name});
    for (REGSAM view : kBothRegistryViews) {
      EXPECT_FALSE(RegistryTestHelperWin::KeyExists(key_path, view));
    }
  }
  for (REGSAM view : kBothRegistryViews) {
    EXPECT_FALSE(RegistryTestHelperWin::KeyExists(kSecurityKeyPath, view));
  }
}

TEST_F(
    RegistryWorkItemsTest,
    HostRegistryWorkItem_UpdateRestoresPreviousValuesAndPreservesPairingOnRollback) {
  base::FilePath v1_dir = temp_dir_.GetPath().Append(L"install_v1");
  base::FilePath v2_dir = temp_dir_.GetPath().Append(L"install_v2");
  HostRegistryWorkItem v1_item(v1_dir);
  ASSERT_TRUE(v1_item.Do());

  std::wstring clients_path = base::StrCat(
      {L"SOFTWARE\\", kChromotingKeyPath, L"\\paired-clients\\clients"});
  std::wstring secrets_path = base::StrCat(
      {L"SOFTWARE\\", kChromotingKeyPath, L"\\paired-clients\\secrets"});
  {
    base::win::RegKey clients_key(HKEY_LOCAL_MACHINE, clients_path.c_str(),
                                  KEY_SET_VALUE);
    ASSERT_TRUE(clients_key.Valid());
    ASSERT_EQ(clients_key.WriteValue(L"client_1", L"Client One"),
              ERROR_SUCCESS);

    base::win::RegKey secrets_key(HKEY_LOCAL_MACHINE, secrets_path.c_str(),
                                  KEY_SET_VALUE);
    ASSERT_TRUE(secrets_key.Valid());
    ASSERT_EQ(secrets_key.WriteValue(L"client_1", L"secret_hash"),
              ERROR_SUCCESS);
  }

  HostRegistryWorkItem update_item(v2_dir);
  EXPECT_TRUE(update_item.Do());

  for (const auto& entry : kNativeMessagingEntries) {
    std::wstring key_path =
        base::StrCat({entry.registry_parent_path, L"\\", entry.host_name});
    std::wstring expected_v2_manifest =
        v2_dir.Append(entry.manifest_file_name).value();
    for (REGSAM view : kBothRegistryViews) {
      EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(key_path, nullptr, view),
                expected_v2_manifest);
    }
  }

  update_item.Rollback();

  // All registry paths must be restored to `v1_dir`, and paired client data
  // must remain intact.
  for (const auto& entry : kNativeMessagingEntries) {
    std::wstring key_path =
        base::StrCat({entry.registry_parent_path, L"\\", entry.host_name});
    std::wstring expected_v1_manifest =
        v1_dir.Append(entry.manifest_file_name).value();
    for (REGSAM view : kBothRegistryViews) {
      EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(key_path, nullptr, view),
                expected_v1_manifest);
    }
  }
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(clients_path, L"client_1"),
            L"Client One");
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(secrets_path, L"client_1"),
            L"secret_hash");
}

TEST_F(RegistryWorkItemsTest,
       HostRegistryWorkItem_PreservesPreExistingChromotingKeyOnRollback) {
  std::wstring clients_path = base::StrCat(
      {L"SOFTWARE\\", kChromotingKeyPath, L"\\paired-clients\\clients"});
  {
    base::win::RegKey existing_key;
    ASSERT_EQ(existing_key.Create(HKEY_LOCAL_MACHINE, clients_path.c_str(),
                                  KEY_WRITE),
              ERROR_SUCCESS);
    ASSERT_EQ(existing_key.WriteValue(L"client_id", L"paired_value"),
              ERROR_SUCCESS);
  }
  HostRegistryWorkItem item(install_dir_);

  EXPECT_TRUE(item.Do());
  item.Rollback();

  EXPECT_TRUE(RegistryTestHelperWin::KeyExists(clients_path));
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(clients_path, L"client_id"),
            L"paired_value");
  for (const auto& entry : kNativeMessagingEntries) {
    std::wstring key_path =
        base::StrCat({entry.registry_parent_path, L"\\", entry.host_name});
    for (REGSAM view : kBothRegistryViews) {
      EXPECT_FALSE(RegistryTestHelperWin::KeyExists(key_path, view));
    }
  }
}

TEST_F(RegistryWorkItemsTest, UnregisterRegistryWorkItem_RemovesEntries) {
  HostRegistryWorkItem register_item(install_dir_);
  ASSERT_TRUE(register_item.Do());

  UnregisterRegistryWorkItem unregister_item;
  EXPECT_TRUE(unregister_item.best_effort());
  EXPECT_FALSE(unregister_item.rollback_enabled());
  EXPECT_TRUE(unregister_item.Do());

  for (const auto& entry : kNativeMessagingEntries) {
    std::wstring key_path =
        base::StrCat({entry.registry_parent_path, L"\\", entry.host_name});
    for (REGSAM view : kBothRegistryViews) {
      EXPECT_FALSE(RegistryTestHelperWin::KeyExists(key_path, view));
    }
  }
}

}  // namespace remoting::installer
