// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/installer/win/setup/legacy_registry_migration.h"

#include <windows.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/numerics/safe_conversions.h"
#include "base/process/process_info.h"
#include "base/strings/strcat.h"
#include "base/test/test_reg_util_win.h"
#include "base/win/registry.h"
#include "base/win/security_descriptor.h"
#include "chrome/installer/util/work_item.h"
#include "remoting/base/registry_test_helper_win.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting::installer {

namespace {

constexpr wchar_t kSourceBase[] = L"SOFTWARE\\TestLegacyHost32";
constexpr wchar_t kDestBase[] = L"SOFTWARE\\TestLegacyHost64";

std::wstring SourcePath(const wchar_t* subkey) {
  return base::StrCat({kSourceBase, L"\\", subkey});
}

std::wstring DestPath(const wchar_t* subkey) {
  return base::StrCat({kDestBase, L"\\", subkey});
}

void WriteString(const std::wstring& key_path,
                 const wchar_t* name,
                 const wchar_t* value) {
  base::win::RegKey key;
  ASSERT_EQ(key.Create(HKEY_LOCAL_MACHINE, key_path.c_str(), KEY_SET_VALUE),
            ERROR_SUCCESS);
  ASSERT_EQ(key.WriteValue(name, value), ERROR_SUCCESS);
}

void WriteDword(const std::wstring& key_path,
                const wchar_t* name,
                DWORD value) {
  base::win::RegKey key;
  ASSERT_EQ(key.Create(HKEY_LOCAL_MACHINE, key_path.c_str(), KEY_SET_VALUE),
            ERROR_SUCCESS);
  ASSERT_EQ(key.WriteValue(name, value), ERROR_SUCCESS);
}

std::unique_ptr<LegacyRegistryMigrationWorkItem> CreateMigrationWorkItem() {
  return LegacyRegistryMigrationWorkItem::CreateForTesting(
      kSourceBase, WorkItem::kWow64Default, kDestBase, WorkItem::kWow64Default);
}

bool Migrate() {
  return CreateMigrationWorkItem()->Do();
}

}  // namespace

class LegacyRegistryMigrationTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_NO_FATAL_FAILURE(
        registry_override_manager_.OverrideRegistry(HKEY_LOCAL_MACHINE));
  }

  registry_util::RegistryOverrideManager registry_override_manager_;
};

TEST_F(LegacyRegistryMigrationTest, MissingSourceKeysAreNoOp) {
  EXPECT_TRUE(Migrate());
  EXPECT_FALSE(RegistryTestHelperWin::KeyExists(kDestBase));
}

TEST_F(LegacyRegistryMigrationTest, CopiesAllPairedClients) {
  ASSERT_NO_FATAL_FAILURE(WriteString(SourcePath(L"paired-clients\\clients"),
                                      L"client-a", L"{\"name\":\"a\"}"));
  ASSERT_NO_FATAL_FAILURE(WriteString(SourcePath(L"paired-clients\\clients"),
                                      L"client-b", L"{\"name\":\"b\"}"));

  EXPECT_TRUE(Migrate());

  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                DestPath(L"paired-clients\\clients"), L"client-a"),
            L"{\"name\":\"a\"}");
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                DestPath(L"paired-clients\\clients"), L"client-b"),
            L"{\"name\":\"b\"}");
}

TEST_F(LegacyRegistryMigrationTest, CopiesPairingSecretsIntoProtectedKey) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to write to the SY/BA-only "
                 << "secrets key.";
  }
  ASSERT_NO_FATAL_FAILURE(WriteString(SourcePath(L"paired-clients\\secrets"),
                                      L"client-a", L"secret"));

  std::unique_ptr<LegacyRegistryMigrationWorkItem> item =
      CreateMigrationWorkItem();
  EXPECT_TRUE(item->Do());

  const std::wstring dest_secrets = DestPath(L"paired-clients\\secrets");
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(dest_secrets, L"client-a"),
            L"secret");

  // Verify the parent key kept inherited permissions rather than receiving the
  // protected DACL meant only for `secrets`.
  base::win::RegKey parent_key(HKEY_LOCAL_MACHINE,
                               DestPath(L"paired-clients").c_str(),
                               KEY_READ | READ_CONTROL);
  ASSERT_TRUE(parent_key.Valid());
  std::optional<base::win::SecurityDescriptor> parent_sd =
      base::win::SecurityDescriptor::FromHandle(
          parent_key.Handle(), base::win::SecurityObjectType::kRegistry,
          DACL_SECURITY_INFORMATION);
  ASSERT_TRUE(parent_sd.has_value());
  EXPECT_FALSE(parent_sd->dacl_protected());

  base::win::RegKey secrets_key(HKEY_LOCAL_MACHINE, dest_secrets.c_str(),
                                KEY_READ | READ_CONTROL);
  ASSERT_TRUE(secrets_key.Valid());
  std::optional<base::win::SecurityDescriptor> sd =
      base::win::SecurityDescriptor::FromHandle(
          secrets_key.Handle(), base::win::SecurityObjectType::kRegistry,
          DACL_SECURITY_INFORMATION);
  ASSERT_TRUE(sd.has_value());
  EXPECT_TRUE(sd->dacl_protected());
  std::optional<std::wstring> dacl_sddl = sd->ToSddl(DACL_SECURITY_INFORMATION);
  ASSERT_TRUE(dacl_sddl.has_value());
  EXPECT_TRUE(*dacl_sddl == L"D:P(A;;GA;;;BA)(A;;GA;;;SY)" ||
              *dacl_sddl == L"D:PAI(A;;GA;;;BA)(A;;GA;;;SY)" ||
              *dacl_sddl == L"D:P(A;;KA;;;BA)(A;;KA;;;SY)" ||
              *dacl_sddl == L"D:PAI(A;;KA;;;BA)(A;;KA;;;SY)")
      << "Unexpected DACL SDDL: " << *dacl_sddl;

  parent_key.Close();
  secrets_key.Close();
  item->Rollback();
  EXPECT_FALSE(RegistryTestHelperWin::KeyExists(dest_secrets));
  EXPECT_FALSE(RegistryTestHelperWin::KeyExists(DestPath(L"paired-clients")));
}

TEST_F(LegacyRegistryMigrationTest, CopiesAllHostSettings) {
  ASSERT_NO_FATAL_FAILURE(
      WriteString(SourcePath(L"HostSettings"), L"setting_a", L"value_a"));
  ASSERT_NO_FATAL_FAILURE(
      WriteString(SourcePath(L"HostSettings"), L"setting_b", L"value_b"));

  EXPECT_TRUE(Migrate());

  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(DestPath(L"HostSettings"),
                                                   L"setting_a"),
            L"value_a");
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(DestPath(L"HostSettings"),
                                                   L"setting_b"),
            L"value_b");
}

TEST_F(LegacyRegistryMigrationTest, CopiesOnlyKnownSettingValues) {
  ASSERT_NO_FATAL_FAILURE(WriteDword(SourcePath(L"logging"), L"LogToFile", 1));
  ASSERT_NO_FATAL_FAILURE(
      WriteDword(SourcePath(L"logging"), L"LogToEventLog", 0));
  ASSERT_NO_FATAL_FAILURE(
      WriteDword(SourcePath(L"logging"), L"UnknownSetting", 1));
  ASSERT_NO_FATAL_FAILURE(WriteDword(SourcePath(L"peer-connection"),
                                     L"UsePeerConnectionProcess", 1));
  ASSERT_NO_FATAL_FAILURE(WriteString(SourcePath(L"crashpad"), L"UploadUrl",
                                      L"https://example.test/upload"));
  ASSERT_NO_FATAL_FAILURE(
      WriteDword(SourcePath(L"crashpad"), L"DisableRateLimit", 1));
  ASSERT_NO_FATAL_FAILURE(
      WriteDword(SourcePath(L"crashpad"), L"UnknownCrashpadSetting", 1));

  EXPECT_TRUE(Migrate());

  EXPECT_EQ(
      RegistryTestHelperWin::ReadDwordValue(DestPath(L"logging"), L"LogToFile"),
      1u);
  EXPECT_EQ(RegistryTestHelperWin::ReadDwordValue(DestPath(L"logging"),
                                                  L"LogToEventLog"),
            0u);
  EXPECT_FALSE(RegistryTestHelperWin::ReadDwordValue(DestPath(L"logging"),
                                                     L"UnknownSetting")
                   .has_value());
  EXPECT_EQ(RegistryTestHelperWin::ReadDwordValue(DestPath(L"peer-connection"),
                                                  L"UsePeerConnectionProcess"),
            1u);
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(DestPath(L"crashpad"),
                                                   L"UploadUrl"),
            L"https://example.test/upload");
  EXPECT_EQ(RegistryTestHelperWin::ReadDwordValue(DestPath(L"crashpad"),
                                                  L"DisableRateLimit"),
            1u);
  EXPECT_FALSE(RegistryTestHelperWin::ReadDwordValue(DestPath(L"crashpad"),
                                                     L"UnknownCrashpadSetting")
                   .has_value());
}

TEST_F(LegacyRegistryMigrationTest, MatchesKnownValueNamesCaseInsensitively) {
  ASSERT_NO_FATAL_FAILURE(WriteDword(SourcePath(L"logging"), L"logtofile", 1));

  EXPECT_TRUE(Migrate());

  EXPECT_EQ(
      RegistryTestHelperWin::ReadDwordValue(DestPath(L"logging"), L"LogToFile"),
      1u);
}

TEST_F(LegacyRegistryMigrationTest, DoesNotCreateKeysWithoutKnownValues) {
  ASSERT_NO_FATAL_FAILURE(
      WriteDword(SourcePath(L"peer-connection"), L"UnknownSetting", 1));

  EXPECT_TRUE(Migrate());

  EXPECT_FALSE(RegistryTestHelperWin::KeyExists(DestPath(L"peer-connection")));
}

TEST_F(LegacyRegistryMigrationTest, DoesNotOverwriteExistingValues) {
  ASSERT_NO_FATAL_FAILURE(WriteString(SourcePath(L"paired-clients\\clients"),
                                      L"client-a", L"legacy-a"));
  ASSERT_NO_FATAL_FAILURE(WriteString(SourcePath(L"paired-clients\\clients"),
                                      L"client-b", L"legacy-b"));
  ASSERT_NO_FATAL_FAILURE(WriteString(SourcePath(L"paired-clients\\clients"),
                                      L"client-c", L"legacy-c"));
  ASSERT_NO_FATAL_FAILURE(WriteString(DestPath(L"paired-clients\\clients"),
                                      L"client-b", L"current"));
  ASSERT_NO_FATAL_FAILURE(WriteDword(SourcePath(L"logging"), L"LogToFile", 1));
  ASSERT_NO_FATAL_FAILURE(WriteDword(DestPath(L"logging"), L"LogToFile", 0));

  EXPECT_TRUE(Migrate());

  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                DestPath(L"paired-clients\\clients"), L"client-a"),
            L"legacy-a");
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                DestPath(L"paired-clients\\clients"), L"client-b"),
            L"current");
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                DestPath(L"paired-clients\\clients"), L"client-c"),
            L"legacy-c");
  EXPECT_EQ(
      RegistryTestHelperWin::ReadDwordValue(DestPath(L"logging"), L"LogToFile"),
      0u);
}

TEST_F(LegacyRegistryMigrationTest, SameKeyMigrationPreservesValues) {
  ASSERT_NO_FATAL_FAILURE(WriteString(SourcePath(L"paired-clients\\clients"),
                                      L"client-a", L"{\"name\":\"a\"}"));
  ASSERT_NO_FATAL_FAILURE(WriteDword(SourcePath(L"logging"), L"LogToFile", 1));

  EXPECT_TRUE(LegacyRegistryMigrationWorkItem::CreateForTesting(
                  kSourceBase, WorkItem::kWow64Default, kSourceBase,
                  WorkItem::kWow64Default)
                  ->Do());

  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                SourcePath(L"paired-clients\\clients"), L"client-a"),
            L"{\"name\":\"a\"}");
  EXPECT_EQ(RegistryTestHelperWin::ReadDwordValue(SourcePath(L"logging"),
                                                  L"LogToFile"),
            1u);
}

TEST_F(LegacyRegistryMigrationTest, PreservesBinaryValueTypeAndBytes) {
  const struct {
    const wchar_t* name;
    std::vector<uint8_t> bytes;
  } kCases[] = {
      {L"binary_setting", {0x01, 0x02, 0x00, 0xFE, 0xFF}},
      {L"empty_binary", {}},
  };
  {
    base::win::RegKey key;
    ASSERT_EQ(key.Create(HKEY_LOCAL_MACHINE,
                         SourcePath(L"HostSettings").c_str(), KEY_SET_VALUE),
              ERROR_SUCCESS);
    for (const auto& tc : kCases) {
      ASSERT_EQ(key.WriteValue(
                    tc.name, tc.bytes.empty() ? nullptr : tc.bytes.data(),
                    base::checked_cast<DWORD>(tc.bytes.size()), REG_BINARY),
                ERROR_SUCCESS);
    }
  }

  EXPECT_TRUE(Migrate());

  for (const auto& tc : kCases) {
    EXPECT_EQ(RegistryTestHelperWin::ReadBinaryValue(DestPath(L"HostSettings"),
                                                     tc.name),
              tc.bytes);
  }
}

TEST_F(LegacyRegistryMigrationTest,
       ReturnsFalseOnDestinationKeyFailureAndContinuesRemainingEntries) {
  // Pre-create `paired-clients` as a volatile key so creating the non-volatile
  // `clients` subkey fails with `ERROR_CHILD_MUST_BE_VOLATILE`.
  {
    base::win::RegKey base_key;
    ASSERT_EQ(
        base_key.Create(HKEY_LOCAL_MACHINE, kDestBase, KEY_CREATE_SUB_KEY),
        ERROR_SUCCESS);
    HKEY raw_key = nullptr;
    ASSERT_EQ(::RegCreateKeyExW(base_key.Handle(), L"paired-clients",
                                /*Reserved=*/0, /*lpClass=*/nullptr,
                                REG_OPTION_VOLATILE, KEY_WRITE,
                                /*lpSecurityAttributes=*/nullptr, &raw_key,
                                /*lpdwDisposition=*/nullptr),
              ERROR_SUCCESS);
    base::win::RegKey volatile_parent(raw_key);
  }
  ASSERT_NO_FATAL_FAILURE(WriteString(SourcePath(L"paired-clients\\clients"),
                                      L"client-a", L"{\"name\":\"a\"}"));
  ASSERT_NO_FATAL_FAILURE(WriteDword(SourcePath(L"logging"), L"LogToFile", 1));

  std::unique_ptr<LegacyRegistryMigrationWorkItem> item =
      CreateMigrationWorkItem();
  EXPECT_FALSE(item->Do());

  EXPECT_FALSE(
      RegistryTestHelperWin::KeyExists(DestPath(L"paired-clients\\clients")));
  EXPECT_EQ(
      RegistryTestHelperWin::ReadDwordValue(DestPath(L"logging"), L"LogToFile"),
      1u);

  // Rollback after a partial failure removes the values/keys written by `Do()`.
  item->Rollback();
  EXPECT_FALSE(RegistryTestHelperWin::KeyExists(DestPath(L"logging")));
  EXPECT_TRUE(RegistryTestHelperWin::KeyExists(DestPath(L"paired-clients")));
}

TEST_F(LegacyRegistryMigrationTest,
       RollbackRemovesCopiedValuesAndPreservesPreExistingValues) {
  ASSERT_NO_FATAL_FAILURE(WriteString(SourcePath(L"paired-clients\\clients"),
                                      L"client-a", L"legacy-a"));
  ASSERT_NO_FATAL_FAILURE(WriteString(DestPath(L"paired-clients\\clients"),
                                      L"existing", L"keep-me"));
  ASSERT_NO_FATAL_FAILURE(WriteDword(SourcePath(L"logging"), L"LogToFile", 1));

  std::unique_ptr<LegacyRegistryMigrationWorkItem> item =
      CreateMigrationWorkItem();
  ASSERT_TRUE(item->Do());
  ASSERT_EQ(RegistryTestHelperWin::ReadStringValue(
                DestPath(L"paired-clients\\clients"), L"client-a"),
            L"legacy-a");
  ASSERT_EQ(
      RegistryTestHelperWin::ReadDwordValue(DestPath(L"logging"), L"LogToFile"),
      1u);

  item->Rollback();

  EXPECT_FALSE(RegistryTestHelperWin::ReadStringValue(
                   DestPath(L"paired-clients\\clients"), L"client-a")
                   .has_value());
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                DestPath(L"paired-clients\\clients"), L"existing"),
            L"keep-me");
  EXPECT_FALSE(RegistryTestHelperWin::KeyExists(DestPath(L"logging")));
}

}  // namespace remoting::installer
