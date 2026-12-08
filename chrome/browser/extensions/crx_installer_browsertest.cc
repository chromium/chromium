// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/crx_installer.h"

#include <stddef.h>

#include <array>
#include <memory>
#include <optional>
#include <utility>

#include "base/at_exit.h"
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/json/json_writer.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/one_shot_event.h"
#include "base/run_loop.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "build/build_config.h"
#include "build/chromeos_buildflags.h"
#include "chrome/browser/ash/profiles/profile_helper.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/download/download_crx_util.h"
#include "chrome/browser/extensions/extension_browser_test_util.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/extensions/extension_install_prompt.h"
#include "chrome/browser/extensions/extension_install_prompt_show_params.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/extensions/extension_util.h"
#include "chrome/browser/extensions/forced_extensions/install_stage_tracker_factory.h"
#include "chrome/browser/extensions/sync/extension_sync_util.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/prefs/incognito_mode_prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#include "chrome/browser/profiles/profile_destroyer.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/download/public/common/mock_download_item.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/safe_browsing/buildflags.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/download_test_observer.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/test_utils.h"
#include "extensions/browser/delayed_install_manager.h"
#include "extensions/browser/extension_dialog_auto_confirm.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_system.h"
#include "extensions/browser/extension_util.h"
#include "extensions/browser/fake_safe_browsing_database_manager.h"
#include "extensions/browser/forced_extensions/install_stage_tracker.h"
#include "extensions/browser/install/crx_install_error.h"
#include "extensions/browser/install/sandboxed_unpacker_failure_reason.h"
#include "extensions/browser/install_approval.h"
#include "extensions/browser/management_policy.h"
#include "extensions/browser/permissions/scripting_permissions_modifier.h"
#include "extensions/browser/permissions_manager.h"
#include "extensions/browser/renderer_startup_helper.h"
#include "extensions/browser/scoped_database_manager_for_test.h"
#include "extensions/browser/test_extension_registry_observer.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/feature_switch.h"
#include "extensions/common/file_util.h"
#include "extensions/common/permissions/api_permission.h"
#include "extensions/common/permissions/permission_set.h"
#include "extensions/common/permissions/permissions_data.h"
#include "extensions/common/switches.h"
#include "extensions/strings/grit/extensions_strings.h"
#include "extensions/test/test_extension_dir.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_switches.h"
#include "chrome/browser/ash/test/kiosk_app_logged_in_browser_test_mixin.h"
#include "chrome/browser/extensions/extension_assets_manager_chromeos.h"
#endif

namespace extensions {

namespace {

class MockInstallPrompt;

// This class holds information about things that happen with a
// MockInstallPrompt. We create the MockInstallPrompt but need to pass
// ownership of it to CrxInstaller, so it isn't safe to hang this data on
// MockInstallPrompt itself because we can't guarantee it's lifetime.
class MockPromptProxy {
 public:
  MockPromptProxy(content::WebContents* web_contents,
                  ScopedTestDialogAutoConfirm::AutoConfirm confirm_mode);

  MockPromptProxy(const MockPromptProxy&) = delete;
  MockPromptProxy& operator=(const MockPromptProxy&) = delete;

  ~MockPromptProxy();

  bool did_succeed() const { return !extension_id_.empty(); }
  const extensions::ExtensionId& extension_id() { return extension_id_; }
  bool confirmation_requested() const { return confirmation_requested_; }
  const std::u16string& error() const { return error_; }

  void set_extension_id(const extensions::ExtensionId& id) {
    extension_id_ = id;
  }
  void set_confirmation_requested(bool requested) {
    confirmation_requested_ = requested;
  }
  void set_error(const std::u16string& error) { error_ = error; }

  std::unique_ptr<ExtensionInstallPrompt> CreatePrompt();

 private:
  // Data used to create a prompt.
  raw_ptr<content::WebContents, DanglingUntriaged> web_contents_;

  // Data reported back to us by the prompt we created.
  bool confirmation_requested_;
  extensions::ExtensionId extension_id_;
  std::u16string error_;

  std::unique_ptr<ScopedTestDialogAutoConfirm> auto_confirm;
};

class MockInstallPrompt : public ExtensionInstallPrompt {
 public:
  MockInstallPrompt(content::WebContents* web_contents, MockPromptProxy* proxy)
      : ExtensionInstallPrompt(web_contents,
                               std::make_unique<InstallPromptData>(
                                   InstallPromptData::UNSET_PROMPT_TYPE)),
        proxy_(proxy) {}

  MockInstallPrompt(const MockInstallPrompt&) = delete;
  MockInstallPrompt& operator=(const MockInstallPrompt&) = delete;

  // Overriding some of the ExtensionInstallUI API.
  void OnInstallSuccess(scoped_refptr<const Extension> extension,
                        SkBitmap* icon) override {
    proxy_->set_extension_id(extension->id());
    proxy_->set_confirmation_requested(did_call_show_dialog());
  }
  void OnInstallFailure(const CrxInstallError& error) override {
    proxy_->set_error(error.message());
    proxy_->set_confirmation_requested(did_call_show_dialog());
  }

 private:
  raw_ptr<MockPromptProxy, AcrossTasksDanglingUntriaged> proxy_;
};

MockPromptProxy::MockPromptProxy(
    content::WebContents* web_contents,
    ScopedTestDialogAutoConfirm::AutoConfirm confirm_mode)
    : web_contents_(web_contents),
      confirmation_requested_(false),
      auto_confirm(new ScopedTestDialogAutoConfirm(confirm_mode)) {}

MockPromptProxy::~MockPromptProxy() = default;

std::unique_ptr<ExtensionInstallPrompt> MockPromptProxy::CreatePrompt() {
  return std::make_unique<MockInstallPrompt>(web_contents_, this);
}

std::unique_ptr<MockPromptProxy> CreateMockPromptProxyForBrowserWithConfirmMode(
    BrowserWindowInterface* browser,
    ScopedTestDialogAutoConfirm::AutoConfirm confirm_mode) {
  return std::make_unique<MockPromptProxy>(
      browser->GetTabStripModel()->GetActiveWebContents(), confirm_mode);
}

std::unique_ptr<MockPromptProxy> CreateMockPromptProxyForBrowser(
    BrowserWindowInterface* browser) {
  return CreateMockPromptProxyForBrowserWithConfirmMode(
      browser, ScopedTestDialogAutoConfirm::ACCEPT);
}

class ManagementPolicyMock : public ManagementPolicy::Provider {
 public:
  ManagementPolicyMock() = default;

  std::string GetDebugPolicyProviderName() const override {
    return "ManagementPolicyMock";
  }

  bool UserMayLoad(const Extension* extension,
                   std::u16string* error) const override {
    if (error) {
      *error = u"Dummy error message";
    }
    return false;
  }
};

}  // namespace

class ExtensionCrxInstallerTest : public ExtensionBrowserTest {
 protected:
  std::unique_ptr<InstallApproval> GetApproval(
      const char* manifest_dir,
      const extensions::ExtensionId& id,
      bool strict_manifest_checks) {
    std::unique_ptr<InstallApproval> result;

    base::ScopedAllowBlockingForTesting allow_io;
    base::FilePath ext_path = test_data_dir_.AppendASCII(manifest_dir);
    std::string error;
    std::optional<base::DictValue> parsed_manifest(
        file_util::LoadManifest(ext_path, &error));
    if (!parsed_manifest || !error.empty()) {
      return result;
    }

    return InstallApproval::CreateWithNoInstallPrompt(
        profile(), id, std::move(*parsed_manifest), strict_manifest_checks);
  }

  const Extension* GetInstalledExtension(
      const extensions::ExtensionId& extension_id) {
    return extension_registry()->GetInstalledExtension(extension_id);
  }

  std::unique_ptr<base::ScopedTempDir> UnpackedCrxTempDir() {
    auto temp_dir = std::make_unique<base::ScopedTempDir>();
    EXPECT_TRUE(temp_dir->CreateUniqueTempDir());
    EXPECT_TRUE(base::PathExists(temp_dir->GetPath()));

    base::FilePath unpacked_path =
        test_data_dir_.AppendASCII("simple_with_popup");
    EXPECT_TRUE(base::PathExists(unpacked_path));
    EXPECT_TRUE(base::CopyDirectory(unpacked_path, temp_dir->GetPath(), false));

    return temp_dir;
  }

  // Helper function that creates a file at |relative_path| within |directory|
  // and fills it with |content|.
  bool AddFileToDirectory(const base::FilePath& directory,
                          const base::FilePath& relative_path,
                          const std::string& content) const {
    const base::FilePath full_path = directory.Append(relative_path);
    if (!CreateDirectory(full_path.DirName())) {
      return false;
    }
    return base::WriteFile(full_path, content);
  }

  void AddExtension(const extensions::ExtensionId& extension_id,
                    const std::string& version) {
    base::ScopedTempDir temp_dir;
    ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
    ASSERT_TRUE(base::PathExists(temp_dir.GetPath()));

    base::FilePath foo_js(FILE_PATH_LITERAL("foo.js"));
    base::FilePath bar_html(FILE_PATH_LITERAL("bar/bar.html"));
    ASSERT_TRUE(AddFileToDirectory(temp_dir.GetPath(), foo_js, "hello"))
        << "Failed to write " << temp_dir.GetPath().value() << "/"
        << foo_js.value();
    ASSERT_TRUE(AddFileToDirectory(temp_dir.GetPath(), bar_html, "world"));

    ExtensionBuilder builder;
    builder.SetManifest(base::DictValue()
                            .Set("name", "My First Extension")
                            .Set("version", version)
                            .Set("manifest_version", 2));
    builder.SetID(extension_id);
    builder.SetPath(temp_dir.GetPath());
    extension_registrar()->AddExtension(builder.Build());

    const Extension* extension = GetInstalledExtension(extension_id);
    ASSERT_NE(nullptr, extension);
    ASSERT_EQ(version, extension->VersionString());
  }

  static void InstallerCallback(base::OnceClosure quit_closure,
                                CrxInstaller::InstallerResultCallback callback,
                                const std::optional<CrxInstallError>& error) {
    if (!callback.is_null()) {
      std::move(callback).Run(error);
    }
    std::move(quit_closure).Run();
  }

  void RunCrxInstaller(const InstallApproval* approval,
                       std::unique_ptr<ExtensionInstallPrompt> prompt,
                       CrxInstaller::InstallerResultCallback callback,
                       const base::FilePath& crx_path) {
    base::RunLoop run_loop;

    scoped_refptr<CrxInstaller> installer(
        CrxInstaller::Create(profile(), std::move(prompt), approval));
    installer->set_allow_silent_install(true);
    installer->set_is_gallery_install(true);
    installer->AddInstallerCallback(
        base::BindOnce(&ExtensionCrxInstallerTest::InstallerCallback,
                       run_loop.QuitWhenIdleClosure(), std::move(callback)));
    installer->InstallCrx(crx_path);

    run_loop.Run();
  }

  void RunCrxInstallerFromUnpackedDirectory(
      std::unique_ptr<ExtensionInstallPrompt> prompt,
      CrxInstaller::InstallerResultCallback callback,
      const extensions::ExtensionId& extension_id,
      const std::string& public_key,
      const base::FilePath& crx_directory) {
    base::RunLoop run_loop;

    scoped_refptr<CrxInstaller> installer(
        CrxInstaller::Create(profile(), std::move(prompt)));
    installer->set_allow_silent_install(true);
    installer->set_is_gallery_install(true);
    installer->AddInstallerCallback(
        base::BindOnce(&ExtensionCrxInstallerTest::InstallerCallback,
                       run_loop.QuitWhenIdleClosure(), std::move(callback)));
    installer->set_delete_source(true);
    installer->InstallUnpackedCrx(extension_id, public_key, crx_directory);

    run_loop.Run();
  }

  void RunUpdateExtension(std::unique_ptr<ExtensionInstallPrompt> prompt,
                          const extensions::ExtensionId& extension_id,
                          const std::string& public_key,
                          const base::FilePath& unpacked_dir,
                          CrxInstaller::InstallerResultCallback callback) {
    base::RunLoop run_loop;

    scoped_refptr<CrxInstaller> installer(
        CrxInstaller::Create(profile(), std::move(prompt)));
    installer->set_delete_source(true);
    installer->AddInstallerCallback(
        base::BindOnce(&ExtensionCrxInstallerTest::InstallerCallback,
                       run_loop.QuitWhenIdleClosure(), std::move(callback)));
    installer->UpdateExtensionFromUnpackedCrx(extension_id, public_key,
                                              unpacked_dir);

    run_loop.Run();
  }

  // Installs a crx from |crx_relpath| (a path relative to the extension test
  // data dir) with expected id |id|.
  void InstallWithPrompt(const char* ext_relpath,
                         const extensions::ExtensionId& id,
                         CrxInstaller::InstallerResultCallback callback,
                         MockPromptProxy* mock_install_prompt) {
    base::FilePath ext_path = test_data_dir_.AppendASCII(ext_relpath);

    std::unique_ptr<InstallApproval> approval;
    if (!id.empty()) {
      approval = GetApproval(ext_relpath, id, true);
    }

    base::FilePath crx_path = PackExtension(ext_path);
    EXPECT_FALSE(crx_path.empty());
    RunCrxInstaller(approval.get(), mock_install_prompt->CreatePrompt(),
                    std::move(callback), crx_path);

    EXPECT_TRUE(mock_install_prompt->did_succeed());
  }

  // Installs an extension and checks that it has scopes granted IFF
  // |record_oauth2_grant| is true.
  void CheckHasEmptyScopesAfterInstall(
      const std::string& ext_relpath,
      CrxInstaller::InstallerResultCallback callback,
      bool record_oauth2_grant) {
    std::unique_ptr<MockPromptProxy> mock_prompt =
        CreateMockPromptProxyForBrowser(browser());

    InstallWithPrompt("browsertest/scopes", std::string(), std::move(callback),
                      mock_prompt.get());

    std::unique_ptr<const PermissionSet> permissions =
        ExtensionPrefs::Get(profile())->GetGrantedPermissions(
            mock_prompt->extension_id());
    ASSERT_TRUE(permissions.get());
  }
};

class ExtensionCrxInstallerTestWithExperimentalApis
    : public ExtensionCrxInstallerTest {
 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    ExtensionCrxInstallerTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kEnableExperimentalExtensionApis);
  }
};

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest,
                       ExperimentalExtensionFromGallery) {
  // Gallery-installed extensions should have their experimental permission
  // preserved, since we allow the Webstore to make that decision.
  const Extension* extension = InstallExtensionFromWebstore(
      test_data_dir_.AppendASCII("experimental.crx"), 1);
  ASSERT_TRUE(extension);
  EXPECT_TRUE(extension->permissions_data()->HasAPIPermission(
      mojom::APIPermissionID::kExperimental));
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest,
                       ExperimentalExtensionFromOutsideGallery) {
  // Non-gallery-installed extensions should lose their experimental
  // permission if the flag isn't enabled.
  const Extension* extension =
      InstallExtension(test_data_dir_.AppendASCII("experimental.crx"), 1);
  ASSERT_TRUE(extension);
  EXPECT_FALSE(extension->permissions_data()->HasAPIPermission(
      mojom::APIPermissionID::kExperimental));
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTestWithExperimentalApis,
                       ExperimentalExtensionFromOutsideGalleryWithFlag) {
  // Non-gallery-installed extensions should maintain their experimental
  // permission if the flag is enabled.
  const Extension* extension =
      InstallExtension(test_data_dir_.AppendASCII("experimental.crx"), 1);
  ASSERT_TRUE(extension);
  EXPECT_TRUE(extension->permissions_data()->HasAPIPermission(
      mojom::APIPermissionID::kExperimental));
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTestWithExperimentalApis,
                       PlatformAppCrx) {
  EXPECT_TRUE(InstallExtension(
      test_data_dir_.AppendASCII("minimal_platform_app.crx"), 1));
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest, BlockedFileTypes) {
  const Extension* extension =
      InstallExtension(test_data_dir_.AppendASCII("blocked_file_types.crx"), 1);
  base::ScopedAllowBlockingForTesting allow_io;
  EXPECT_TRUE(base::PathExists(extension->path().AppendASCII("test.html")));
  EXPECT_TRUE(base::PathExists(extension->path().AppendASCII("test.nexe")));
  EXPECT_FALSE(base::PathExists(extension->path().AppendASCII("test1.EXE")));
  EXPECT_FALSE(base::PathExists(extension->path().AppendASCII("test2.exe")));
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest, AllowedThemeFileTypes) {
  const Extension* extension = InstallExtension(
      test_data_dir_.AppendASCII("theme_with_extension.crx"), 1);
  ASSERT_TRUE(extension);
  const base::FilePath& path = extension->path();
  base::ScopedAllowBlockingForTesting allow_io;
  EXPECT_TRUE(
      base::PathExists(path.AppendASCII("images/theme_frame_camo.PNG")));
  EXPECT_TRUE(
      base::PathExists(path.AppendASCII("images/theme_ntp_background.png")));
  EXPECT_TRUE(base::PathExists(
      path.AppendASCII("images/theme_ntp_background_norepeat.png")));
  EXPECT_TRUE(
      base::PathExists(path.AppendASCII("images/theme_toolbar_camo.png")));
  EXPECT_TRUE(base::PathExists(path.AppendASCII("images/redirect_target.GIF")));
  EXPECT_TRUE(base::PathExists(path.AppendASCII("test.image.bmp")));
  EXPECT_TRUE(
      base::PathExists(path.AppendASCII("test_image_with_no_extension")));

  EXPECT_FALSE(base::PathExists(path.AppendASCII("non_images/test.html")));
  EXPECT_FALSE(base::PathExists(path.AppendASCII("non_images/test.nexe")));
  EXPECT_FALSE(base::PathExists(path.AppendASCII("non_images/test1.EXE")));
  EXPECT_FALSE(base::PathExists(path.AppendASCII("non_images/test2.exe")));
  EXPECT_FALSE(base::PathExists(path.AppendASCII("non_images/test.txt")));
  EXPECT_FALSE(base::PathExists(path.AppendASCII("non_images/test.css")));
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest,
                       PackAndInstallExtensionFromDownload) {
  std::unique_ptr<base::AutoReset<bool>> allow_offstore_install =
      download_crx_util::OverrideOffstoreInstallAllowedForTesting(true);

  const int kNumDownloadsExpected = 1;

  base::FilePath crx_path =
      PackExtension(test_data_dir_.AppendASCII("common/background_page"));
  ASSERT_FALSE(crx_path.empty());
  std::string crx_path_string(crx_path.value().begin(), crx_path.value().end());
  GURL url = GURL(std::string("file:///").append(crx_path_string));

  std::unique_ptr<MockPromptProxy> mock_prompt =
      CreateMockPromptProxyForBrowser(browser());
  download_crx_util::SetMockInstallPromptForTesting(
      mock_prompt->CreatePrompt());

  content::DownloadManager* download_manager = profile()->GetDownloadManager();

  std::unique_ptr<content::DownloadTestObserver> observer(
      new content::DownloadTestObserverTerminal(
          download_manager, kNumDownloadsExpected,
          content::DownloadTestObserver::ON_DANGEROUS_DOWNLOAD_ACCEPT));

  TestExtensionRegistryObserver registry_observer(extension_registry());
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url, ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_NO_WAIT);

  EXPECT_TRUE(registry_observer.WaitForExtensionInstalled());
  EXPECT_TRUE(mock_prompt->confirmation_requested());
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest,
                       DownloadWithoutEligiblePromptWindowIsAborted) {
  Profile* download_profile = profile();
  ASSERT_TRUE(CreateIncognitoBrowser());
  CloseBrowserSynchronously(browser());
  IncognitoModePrefs::SetAvailability(
      download_profile->GetPrefs(), policy::IncognitoModeAvailability::kForced);

  const GURL url("https://example.test/extension.crx");
  testing::NiceMock<download::MockDownloadItem> download;
  ON_CALL(download, GetURL()).WillByDefault(testing::ReturnRef(url));
  scoped_refptr<CrxInstaller> installer =
      download_crx_util::CreateCrxInstaller(download_profile, download);
  installer->set_off_store_install_allow_reason(
      CrxInstaller::OffStoreInstallAllowedInTest);
  TestExtensionDir dir;
  dir.WriteManifest(R"({"name":"Test","version":"1","manifest_version":3})");
  const base::FilePath crx = dir.Pack();
  ASSERT_FALSE(crx.empty());

  base::test::TestFuture<std::optional<CrxInstallError>> done;
  installer->AddInstallerCallback(
      done.GetCallback<const std::optional<CrxInstallError>&>());
  installer->InstallCrx(crx);
  const std::optional<CrxInstallError> error = done.Take();
  ASSERT_TRUE(error);
  EXPECT_EQ(CrxInstallErrorDetail::USER_ABORTED, error->detail());
}

// Tests that scopes are only granted if |record_oauth2_grant_| on the prompt is
// true.
IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTestWithExperimentalApis,
                       GrantScopes) {
  EXPECT_NO_FATAL_FAILURE(CheckHasEmptyScopesAfterInstall(
      "browsertest/scopes", CrxInstaller::InstallerResultCallback(), true));
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTestWithExperimentalApis,
                       GrantScopes_WithCallback) {
  EXPECT_NO_FATAL_FAILURE(CheckHasEmptyScopesAfterInstall(
      "browsertest/scopes",
      base::BindOnce([](const std::optional<CrxInstallError>& error) {
        EXPECT_EQ(std::nullopt, error);
      }),
      true));
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTestWithExperimentalApis,
                       DoNotGrantScopes) {
  EXPECT_NO_FATAL_FAILURE(CheckHasEmptyScopesAfterInstall(
      "browsertest/scopes", CrxInstaller::InstallerResultCallback(), false));
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTestWithExperimentalApis,
                       DoNotGrantScopes_WithCallback) {
  EXPECT_NO_FATAL_FAILURE(CheckHasEmptyScopesAfterInstall(
      "browsertest/scopes",
      base::BindOnce([](const std::optional<CrxInstallError>& error) {
        EXPECT_EQ(std::nullopt, error);
      }),
      false));
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest, AllowOffStore) {
  const auto kTestData = std::to_array<bool>({false, true});

  for (size_t i = 0; i < std::size(kTestData); ++i) {
    std::unique_ptr<MockPromptProxy> mock_prompt =
        CreateMockPromptProxyForBrowser(browser());

    scoped_refptr<CrxInstaller> crx_installer(
        CrxInstaller::Create(profile(), mock_prompt->CreatePrompt()));
    crx_installer->set_was_triggered_by_user_download();

    if (kTestData[i]) {
      crx_installer->set_off_store_install_allow_reason(
          CrxInstaller::OffStoreInstallAllowedInTest);
    }

    base::RunLoop run_loop;
    crx_installer->AddInstallerCallback(
        base::BindOnce(&ExtensionCrxInstallerTest::InstallerCallback,
                       run_loop.QuitWhenIdleClosure(),
                       CrxInstaller::InstallerResultCallback()));
    crx_installer->InstallCrx(test_data_dir_.AppendASCII("good.crx"));
    // The |mock_prompt| will quit running the loop once the |crx_installer|
    // is done.
    run_loop.Run();
    EXPECT_EQ(kTestData[i], mock_prompt->did_succeed());
    EXPECT_EQ(kTestData[i], mock_prompt->confirmation_requested())
        << kTestData[i];
    if (kTestData[i]) {
      EXPECT_EQ(std::u16string(), mock_prompt->error()) << kTestData[i];
    } else {
      EXPECT_EQ(
          l10n_util::GetStringUTF16(IDS_EXTENSION_INSTALL_DISALLOWED_ON_SITE),
          mock_prompt->error())
          << kTestData[i];
    }
  }
}

// Tests that self-hosted hosted app installation requires a matching download
// host.
IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest,
                       HostedAppExtentRequiresDownloadHost) {
  base::ScopedAllowBlockingForTesting allow_io;

  TestExtensionDir app_dir;
  app_dir.WriteManifest(
      R"({
           "name": "Hosted app",
           "version": "1",
           "manifest_version": 2,
           "app": {
             "urls": ["http://app.example.com/"],
             "launch": {"web_url": "http://app.example.com/"}
           }
         })");
  base::FilePath crx_path = app_dir.Pack();
  ASSERT_FALSE(crx_path.empty());

  auto run_installer =
      [&](const GURL& download_url) -> std::optional<CrxInstallError> {
    std::unique_ptr<MockPromptProxy> mock_prompt =
        CreateMockPromptProxyForBrowser(browser());
    scoped_refptr<CrxInstaller> installer(
        CrxInstaller::Create(profile(), mock_prompt->CreatePrompt()));
    installer->set_off_store_install_allow_reason(
        CrxInstaller::OffStoreInstallAllowedInTest);
    installer->set_original_mime_type(Extension::kMimeType);
    installer->set_apps_require_extension_mime_type(true);
    installer->set_download_url(download_url);

    base::test::TestFuture<std::optional<CrxInstallError>>
        installer_done_future;
    installer->AddInstallerCallback(
        installer_done_future
            .GetCallback<const std::optional<CrxInstallError>&>());
    installer->InstallCrx(crx_path);
    return installer_done_future.Take();
  };

  // The download host does not cover the app's web extent, so the install
  // must be rejected.
  std::optional<CrxInstallError> result =
      run_installer(GURL("http://other.example.com/app.crx"));
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(CrxInstallErrorDetail::INCORRECT_INSTALL_HOST, result->detail());

  // No download URL is available (for example, the file was dropped from
  // disk); there is no host to compare against, so the install must be
  // rejected.
  result = run_installer(GURL());
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(CrxInstallErrorDetail::INCORRECT_INSTALL_HOST, result->detail());

  // The app's web extent is limited to the host (or a subdomain of the host)
  // it was downloaded from, so the install is allowed.
  EXPECT_EQ(std::nullopt,
            run_installer(GURL("http://app.example.com/app.crx")));
  EXPECT_EQ(std::nullopt, run_installer(GURL("http://example.com/app.crx")));
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest, HiDpiThemeTest) {
  base::FilePath crx_path = test_data_dir_.AppendASCII("theme_hidpi_crx");
  crx_path = crx_path.AppendASCII("theme_hidpi.crx");

  ASSERT_TRUE(InstallExtension(crx_path, 1));

  const extensions::ExtensionId extension_id(
      "gllekhaobjnhgeagipipnkpmmmpchacm");
  ExtensionRegistry* registry = ExtensionRegistry::Get(profile());
  const Extension* extension =
      registry->enabled_extensions().GetByID(extension_id);
  ASSERT_TRUE(extension);
  EXPECT_EQ(extension_id, extension->id());

  UninstallExtension(extension_id);
  EXPECT_FALSE(registry->enabled_extensions().GetByID(extension_id));
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest,
                       InstallDelayedUntilNextUpdate) {
  const extensions::ExtensionId extension_id(
      "ldnnhddmnhbkjipkidpdiheffobcpfmf");
  base::FilePath base_path = test_data_dir_.AppendASCII("delayed_install");

  ExtensionRegistry* registry = ExtensionRegistry::Get(profile());
  ASSERT_TRUE(registry);

  // Install version 1 of the test extension. This extension does not have
  // a background page but does have a browser action.
  base::FilePath v1_path = PackExtension(base_path.AppendASCII("v1"));
  ASSERT_FALSE(v1_path.empty());
  ASSERT_TRUE(InstallExtension(v1_path, 1));
  const Extension* extension =
      registry->enabled_extensions().GetByID(extension_id);
  ASSERT_TRUE(extension);
  ASSERT_EQ(extension_id, extension->id());
  ASSERT_EQ("1.0", extension->version().GetString());

  // Make test extension non-idle by opening the extension's options page.
  ExtensionTabUtil::OpenOptionsPage(extension, browser());
  WaitForExtensionNotIdle(extension_id);

  // Install version 2 of the extension and check that it is indeed delayed.
  base::FilePath v2_path = PackExtension(base_path.AppendASCII("v2"));
  ASSERT_FALSE(v2_path.empty());
  ASSERT_TRUE(UpdateExtensionWaitForIdle(extension_id, v2_path, 0));

  DelayedInstallManager* manager = DelayedInstallManager::Get(profile());
  ASSERT_TRUE(manager);
  ASSERT_EQ(1u, manager->delayed_installs().size());
  extension = registry->enabled_extensions().GetByID(extension_id);
  ASSERT_EQ("1.0", extension->version().GetString());

  // Make the extension idle again by navigating away from the options page.
  // This should not trigger the delayed install.
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), GURL("about:blank")));
  WaitForExtensionIdle(extension_id);
  ASSERT_EQ(1u, manager->delayed_installs().size());
  extension = registry->enabled_extensions().GetByID(extension_id);
  ASSERT_EQ("1.0", extension->version().GetString());

  // Install version 3 of the extension. Because the extension is idle,
  // this install should succeed.
  base::FilePath v3_path = PackExtension(base_path.AppendASCII("v3"));
  ASSERT_FALSE(v3_path.empty());
  ASSERT_TRUE(UpdateExtensionWaitForIdle(extension_id, v3_path, 0));
  extension = registry->enabled_extensions().GetByID(extension_id);
  ASSERT_EQ("3.0", extension->version().GetString());

  // The version 2 delayed install should be cleaned up, and finishing
  // delayed extension installation shouldn't break anything.
  ASSERT_EQ(0u, manager->delayed_installs().size());
  manager->MaybeFinishDelayedInstallations();
  extension = registry->enabled_extensions().GetByID(extension_id);
  ASSERT_EQ("3.0", extension->version().GetString());
}

#if BUILDFLAG(FULL_SAFE_BROWSING)
IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest, Blocklist) {
  auto blocklist_db =
      base::MakeRefCounted<FakeSafeBrowsingDatabaseManager>(true);
  ScopedDatabaseManagerForTest scoped_blocklist_db(blocklist_db);

  const extensions::ExtensionId extension_id =
      "gllekhaobjnhgeagipipnkpmmmpchacm";
  blocklist_db->SetUnsafe(extension_id);

  base::FilePath crx_path = test_data_dir_.AppendASCII("theme_hidpi_crx")
                                .AppendASCII("theme_hidpi.crx");
  EXPECT_FALSE(InstallExtension(crx_path, 0));

  auto installation_failure =
      InstallStageTrackerFactory::GetForBrowserContext(profile())->Get(
          extension_id);
  EXPECT_EQ(InstallStageTracker::FailureReason::CRX_INSTALL_ERROR_DECLINED,
            installation_failure.failure_reason);
  EXPECT_EQ(CrxInstallErrorDetail::EXTENSION_IS_BLOCKLISTED,
            installation_failure.install_error_detail);
}
#endif

// Tests that extension disable reasons are properly updated after a delayed
// extension update is finalized.
// Regression test for crbug.com/474530434
IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest,
                       DelayedInstallUpdatesDisableReasons) {
  const ExtensionId extension_id("ldnnhddmnhbkjipkidpdiheffobcpfmf");
  base::FilePath base_path = test_data_dir_.AppendASCII("delayed_install");

  ExtensionRegistry* registry = ExtensionRegistry::Get(profile());
  ASSERT_TRUE(registry);

  // Install version 1 of the test extension. This extension does not have
  // a background page but does have a browser action.
  base::FilePath v1_path = PackExtension(base_path.AppendASCII("v1"));
  ASSERT_FALSE(v1_path.empty());
  ASSERT_TRUE(InstallExtension(v1_path, 1));
  const Extension* extension =
      registry->enabled_extensions().GetByID(extension_id);
  ASSERT_TRUE(extension);
  ASSERT_EQ(extension_id, extension->id());
  ASSERT_EQ("1.0", extension->version().GetString());

  // Make test extension non-idle by opening the extension's options page.
  ExtensionTabUtil::OpenOptionsPage(extension, browser());
  WaitForExtensionNotIdle(extension_id);

  // Install version 2 of the extension and check that it is delayed.
  base::FilePath v2_path = PackExtension(base_path.AppendASCII("v2"));
  ASSERT_FALSE(v2_path.empty());
  ASSERT_TRUE(UpdateExtensionWaitForIdle(extension_id, v2_path, 0));

  DelayedInstallManager* manager = DelayedInstallManager::Get(profile());
  ASSERT_TRUE(manager);
  ASSERT_EQ(1u, manager->delayed_installs().size());
  extension = registry->enabled_extensions().GetByID(extension_id);
  ASSERT_EQ("1.0", extension->version().GetString());

  ExtensionPrefs* prefs = ExtensionPrefs::Get(profile());
  ASSERT_TRUE(prefs);
  // Expect these disable reasons to get cleared by the delayed install since
  // they are tied to a particular version of the extension (version 1 in this
  // case), and thus might be fixed by installing a new version.
  prefs->AddDisableReasons(
      extension_id,
      {disable_reason::DisableReason::DISABLE_CORRUPTED,
       disable_reason::DisableReason::DISABLE_UNSUPPORTED_REQUIREMENT});

  manager->FinishDelayedInstallationIfReady(extension_id, true);
  extension = registry->enabled_extensions().GetByID(extension_id);
  ASSERT_EQ("2.0", extension->version().GetString());
  auto disable_reasons = prefs->GetDisableReasons(extension_id);
  EXPECT_TRUE(disable_reasons.empty());

  // Verify delayed install state is fully cleaned up.
  EXPECT_EQ(0u, manager->delayed_installs().size());
  EXPECT_FALSE(prefs->GetDelayedInstallExtensionInfo(extension_id));

  // Make test extension non-idle by opening the extension's options page.
  ExtensionTabUtil::OpenOptionsPage(extension, browser());
  WaitForExtensionNotIdle(extension_id);

  // Install version 3 of the extension and check that it is delayed.
  base::FilePath v3_path = PackExtension(base_path.AppendASCII("v3"));
  ASSERT_FALSE(v3_path.empty());
  ASSERT_TRUE(UpdateExtensionWaitForIdle(extension_id, v3_path, 0));

  ASSERT_EQ(1u, manager->delayed_installs().size());
  extension = registry->enabled_extensions().GetByID(extension_id);
  ASSERT_EQ("2.0", extension->version().GetString());

  // Expect DISABLE_USER_ACTION to remain.
  prefs->AddDisableReasons(
      extension_id,
      {disable_reason::DisableReason::DISABLE_USER_ACTION,
       disable_reason::DisableReason::DISABLE_CORRUPTED,
       disable_reason::DisableReason::DISABLE_UNSUPPORTED_REQUIREMENT});

  manager->FinishDelayedInstallationIfReady(extension_id, true);
  extension = registry->enabled_extensions().GetByID(extension_id);
  EXPECT_FALSE(extension);
  disable_reasons = prefs->GetDisableReasons(extension_id);
  EXPECT_EQ(disable_reasons.size(), 1u);
  EXPECT_THAT(disable_reasons, testing::UnorderedElementsAre(
                                   disable_reason::DISABLE_USER_ACTION));

  // Verify delayed install state is fully cleaned up.
  EXPECT_EQ(0u, manager->delayed_installs().size());
  EXPECT_FALSE(prefs->GetDelayedInstallExtensionInfo(extension_id));
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest, NonStrictManifestCheck) {
  std::unique_ptr<MockPromptProxy> mock_prompt =
      CreateMockPromptProxyForBrowser(browser());

  // We want to simulate the case where the webstore sends a more recent
  // version of the manifest, but the downloaded .crx file is old since
  // the newly published version hasn't fully propagated to all the download
  // servers yet. So load the v2 manifest, but then install the v1 crx file.
  extensions::ExtensionId id = "ooklpoaelmiimcjipecogjfcejghbogp";
  std::unique_ptr<InstallApproval> approval =
      GetApproval("crx_installer/v2_no_permission_change/", id, false);

  RunCrxInstaller(approval.get(), mock_prompt->CreatePrompt(),
                  CrxInstaller::InstallerResultCallback(),
                  test_data_dir_.AppendASCII("crx_installer/v1.crx"));

  EXPECT_TRUE(mock_prompt->did_succeed());
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest,
                       NonStrictManifestCheck_WithCallback) {
  std::unique_ptr<MockPromptProxy> mock_prompt =
      CreateMockPromptProxyForBrowser(browser());

  // We want to simulate the case where the webstore sends a more recent
  // version of the manifest, but the downloaded .crx file is old since
  // the newly published version hasn't fully propagated to all the download
  // servers yet. So load the v2 manifest, but then install the v1 crx file.
  const extensions::ExtensionId id = "ooklpoaelmiimcjipecogjfcejghbogp";
  std::unique_ptr<InstallApproval> approval =
      GetApproval("crx_installer/v2_no_permission_change/", id, false);

  RunCrxInstaller(
      approval.get(), mock_prompt->CreatePrompt(),
      base::BindOnce([](const std::optional<CrxInstallError>& error) {
        EXPECT_EQ(std::nullopt, error);
      }),
      test_data_dir_.AppendASCII("crx_installer/v1.crx"));

  EXPECT_TRUE(mock_prompt->did_succeed());
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest,
                       NonStrictManifestCheck_MismatchingExtensionType) {
  base::ScopedAllowBlockingForTesting allow_io;
  std::unique_ptr<MockPromptProxy> mock_prompt =
      CreateMockPromptProxyForBrowser(browser());

  // Create and pack an extension that doesn't have any install time warnings,
  // so it will pass the privilege increase check.
  TestExtensionDir test_dir;
  test_dir.WriteManifest(
      R"({
         "name": "Test extension",
         "version": "1.0",
         "manifest_version": 3
       })");
  base::FilePath crx_path = test_dir.Pack();
  // The TestExtensionDir writes the pem file to "ext.pem" by default. We use it
  // to derive the extension ID for the packed extension.
  base::FilePath pem_path = crx_path.DirName().AppendASCII("ext.pem");
  {
    base::ScopedAllowBlockingForTesting allow_file_io_in_scope;
    ASSERT_TRUE(base::PathExists(pem_path));
  }
  const ExtensionId id =
      browser_test_util::GetExtensionIdFromPrivateKeyFile(pem_path);

  // Create an approval for a theme with the same ID and version.
  ExtensionBuilder theme_builder("Theme");
  theme_builder.SetVersion("1.0").SetManifestKey("theme", base::DictValue());

  std::unique_ptr<InstallApproval> approval =
      InstallApproval::CreateWithNoInstallPrompt(
          profile(), id, theme_builder.BuildManifest().TakeDict(), false);

  // Install the extension CRX using theme approval.
  // This should fail because the types (Extension vs Theme) don't match,
  // even though there is no privilege increase.
  RunCrxInstaller(
      approval.get(), mock_prompt->CreatePrompt(),
      base::BindOnce([](const std::optional<CrxInstallError>& error) {
        ASSERT_NE(std::nullopt, error);
        EXPECT_EQ(CrxInstallErrorType::OTHER, error->type());
        EXPECT_EQ(CrxInstallErrorDetail::MANIFEST_INVALID, error->detail());
      }),
      crx_path);

  EXPECT_FALSE(mock_prompt->did_succeed());
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest,
                       InstallUnpackedCrx_FolderDoesNotExist) {
  base::ScopedAllowBlockingForTesting allow_io;
  std::unique_ptr<MockPromptProxy> mock_prompt =
      CreateMockPromptProxyForBrowser(browser());

  base::ScopedTempDir temp_dir;
  EXPECT_TRUE(temp_dir.CreateUniqueTempDir());

  const base::FilePath folder = temp_dir.GetPath().AppendASCII("abcdef");
  EXPECT_FALSE(base::PathExists(folder));

  const std::string public_key = "123456";
  RunCrxInstallerFromUnpackedDirectory(
      mock_prompt->CreatePrompt(),
      base::BindOnce([](const std::optional<CrxInstallError>& error) {
        ASSERT_NE(std::nullopt, error);
        ASSERT_EQ(CrxInstallErrorType::SANDBOXED_UNPACKER_FAILURE,
                  error->type());
        EXPECT_EQ(SandboxedUnpackerFailureReason::DIRECTORY_MOVE_FAILED,
                  error->sandbox_failure_detail());
      }),
      std::string(), public_key, folder);

  EXPECT_FALSE(mock_prompt->did_succeed());
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest,
                       InstallUnpackedCrx_EmptyFolder) {
  base::ScopedAllowBlockingForTesting allow_io;
  std::unique_ptr<MockPromptProxy> mock_prompt =
      CreateMockPromptProxyForBrowser(browser());

  base::ScopedTempDir temp_dir;
  EXPECT_TRUE(temp_dir.CreateUniqueTempDir());
  EXPECT_TRUE(base::PathExists(temp_dir.GetPath()));

  const std::string public_key = "123456";
  RunCrxInstallerFromUnpackedDirectory(
      mock_prompt->CreatePrompt(),
      base::BindOnce([](const std::optional<CrxInstallError>& error) {
        ASSERT_NE(std::nullopt, error);
        ASSERT_EQ(CrxInstallErrorType::SANDBOXED_UNPACKER_FAILURE,
                  error->type());
        EXPECT_EQ(SandboxedUnpackerFailureReason::UNPACKER_CLIENT_FAILED,
                  error->sandbox_failure_detail());
      }),
      std::string(), public_key, temp_dir.GetPath());

  EXPECT_FALSE(mock_prompt->did_succeed());
  EXPECT_FALSE(base::PathExists(temp_dir.GetPath()));
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest,
                       InstallUnpackedCrx_InvalidPublicKey) {
  base::ScopedAllowBlockingForTesting allow_io;
  std::unique_ptr<MockPromptProxy> mock_prompt =
      CreateMockPromptProxyForBrowser(browser());

  base::ScopedTempDir temp_dir;
  EXPECT_TRUE(temp_dir.CreateUniqueTempDir());
  EXPECT_TRUE(base::PathExists(temp_dir.GetPath()));

  const base::FilePath unpacked_path =
      test_data_dir_.AppendASCII("simple_with_popup");
  EXPECT_TRUE(base::PathExists(unpacked_path));
  EXPECT_TRUE(base::CopyDirectory(unpacked_path, temp_dir.GetPath(), false));

  const std::string public_key = "123456";
  RunCrxInstallerFromUnpackedDirectory(
      mock_prompt->CreatePrompt(),
      base::BindOnce([](const std::optional<CrxInstallError>& error) {
        ASSERT_NE(std::nullopt, error);
        ASSERT_EQ(CrxInstallErrorType::SANDBOXED_UNPACKER_FAILURE,
                  error->type());
        EXPECT_EQ(SandboxedUnpackerFailureReason::INVALID_MANIFEST,
                  error->sandbox_failure_detail());
      }),
      std::string(), public_key, temp_dir.GetPath());

  EXPECT_FALSE(mock_prompt->did_succeed());
  EXPECT_FALSE(base::PathExists(temp_dir.GetPath()));
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest, InstallUnpackedCrx_Success) {
  base::ScopedAllowBlockingForTesting allow_io;
  std::unique_ptr<MockPromptProxy> mock_prompt =
      CreateMockPromptProxyForBrowser(browser());

  base::ScopedTempDir temp_dir;
  EXPECT_TRUE(temp_dir.CreateUniqueTempDir());
  EXPECT_TRUE(base::PathExists(temp_dir.GetPath()));

  const base::FilePath unpacked_path =
      test_data_dir_.AppendASCII("simple_with_popup");
  EXPECT_TRUE(base::PathExists(unpacked_path));
  EXPECT_TRUE(base::CopyDirectory(unpacked_path, temp_dir.GetPath(), false));

  const std::string public_key =
      "MIGfMA0GCSqGSIb3DQEBAQUAA4GNADCBiQKBgQC8c4fBSPZ6utYoZ8NiWF/"
      "DSaimBhihjwgOsskyleFGaurhi3TDClTVSGPxNkgCzrz0wACML7M4aNjpd05qupdbR2d294j"
      "kDuI7caxEGUucpP7GJRRHnm8Sx+"
      "y0ury28n8jbN0PnInKKWcxpIXXmNQyC19HBuO3QIeUq9Dqc+7YFQIDAQAB";
  RunCrxInstallerFromUnpackedDirectory(
      mock_prompt->CreatePrompt(),
      base::BindOnce([](const std::optional<CrxInstallError>& error) {
        EXPECT_EQ(std::nullopt, error);
      }),
      std::string(), public_key, temp_dir.GetPath());

  EXPECT_TRUE(mock_prompt->did_succeed());
  EXPECT_FALSE(base::PathExists(temp_dir.GetPath()));
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest,
                       UpdateExtensionFromUnpackedCrx_NewExtension) {
  base::ScopedAllowBlockingForTesting allow_io;
  std::unique_ptr<MockPromptProxy> mock_prompt =
      CreateMockPromptProxyForBrowser(browser());

  // Update won't work as the extension doesn't exist.
  const extensions::ExtensionId extension_id =
      "ldnnhddmnhbkjipkidpdiheffobcpfmf";
  const std::string public_key =
      "MIGfMA0GCSqGSIb3DQEBAQUAA4GNADCBiQKBgQC8c4fBSPZ6utYoZ8NiWF/"
      "DSaimBhihjwgOsskyleFGaurhi3TDClTVSGPxNkgCzrz0wACML7M4aNjpd05qupdbR2d294j"
      "kDuI7caxEGUucpP7GJRRHnm8Sx+"
      "y0ury28n8jbN0PnInKKWcxpIXXmNQyC19HBuO3QIeUq9Dqc+7YFQIDAQAB";
  ASSERT_EQ(nullptr, GetInstalledExtension(extension_id));
  auto temp_dir = UnpackedCrxTempDir();
  RunUpdateExtension(
      mock_prompt->CreatePrompt(), extension_id, public_key,
      temp_dir->GetPath(),
      base::BindOnce([](const std::optional<CrxInstallError>& error) {
        ASSERT_NE(std::nullopt, error);
        EXPECT_EQ(CrxInstallErrorType::OTHER, error->type());
        EXPECT_EQ(CrxInstallErrorDetail::UPDATE_NON_EXISTING_EXTENSION,
                  error->detail());
      }));

  // The unpacked folder should be deleted.
  EXPECT_FALSE(mock_prompt->did_succeed());
  EXPECT_FALSE(base::PathExists(temp_dir->GetPath()));
  EXPECT_EQ(nullptr, GetInstalledExtension(extension_id));
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest,
                       UpdateExtensionFromUnpackedCrx_UpdateExistingExtension) {
  base::ScopedAllowBlockingForTesting allow_io;
  std::unique_ptr<MockPromptProxy> mock_prompt =
      CreateMockPromptProxyForBrowser(browser());

  const extensions::ExtensionId extension_id =
      "ldnnhddmnhbkjipkidpdiheffobcpfmf";
  const std::string public_key =
      "MIGfMA0GCSqGSIb3DQEBAQUAA4GNADCBiQKBgQC8c4fBSPZ6utYoZ8NiWF/"
      "DSaimBhihjwgOsskyleFGaurhi3TDClTVSGPxNkgCzrz0wACML7M4aNjpd05qupdbR2d294j"
      "kDuI7caxEGUucpP7GJRRHnm8Sx+"
      "y0ury28n8jbN0PnInKKWcxpIXXmNQyC19HBuO3QIeUq9Dqc+7YFQIDAQAB";

  // Test updating an existing extension.
  AddExtension(extension_id, /*version=*/"0.0");

  base::HistogramTester histogram_tester;

  auto temp_dir = UnpackedCrxTempDir();
  RunUpdateExtension(
      mock_prompt->CreatePrompt(), extension_id, public_key,
      temp_dir->GetPath(),
      base::BindOnce([](const std::optional<CrxInstallError>& error) {
        EXPECT_EQ(std::nullopt, error);
      }));

  EXPECT_TRUE(mock_prompt->did_succeed());

  // The unpacked folder should be deleted.
  EXPECT_FALSE(base::PathExists(temp_dir->GetPath()));

  histogram_tester.ExpectUniqueSample(
      "Extensions.SandboxUnpackSuccessForUpdates", true,
      /*expected_bucket_count=*/1);

  const Extension* extension = GetInstalledExtension(extension_id);
  ASSERT_NE(nullptr, extension);
  EXPECT_EQ("1.0", extension->VersionString());
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest,
                       UpdateExtensionFromUnpackedCrx_InvalidPublicKey) {
  base::ScopedAllowBlockingForTesting allow_io;
  std::unique_ptr<MockPromptProxy> mock_prompt =
      CreateMockPromptProxyForBrowser(browser());

  const extensions::ExtensionId extension_id =
      "ldnnhddmnhbkjipkidpdiheffobcpfmf";
  const std::string public_key = "invalid public key";

  // Test updating an existing extension.
  AddExtension(extension_id, /*version=*/"0.0");

  auto temp_dir = UnpackedCrxTempDir();
  RunUpdateExtension(
      mock_prompt->CreatePrompt(), extension_id, public_key,
      temp_dir->GetPath(),
      base::BindOnce([](const std::optional<CrxInstallError>& error) {
        ASSERT_NE(std::nullopt, error);
        ASSERT_EQ(CrxInstallErrorType::SANDBOXED_UNPACKER_FAILURE,
                  error->type());
        EXPECT_EQ(SandboxedUnpackerFailureReason::INVALID_MANIFEST,
                  error->sandbox_failure_detail());
      }));

  EXPECT_FALSE(mock_prompt->did_succeed());

  // The unpacked folder should be deleted.
  EXPECT_FALSE(base::PathExists(temp_dir->GetPath()));

  const Extension* extension = GetInstalledExtension(extension_id);
  ASSERT_NE(nullptr, extension);
  EXPECT_EQ("0.0", extension->VersionString());

  auto installation_failure =
      InstallStageTrackerFactory::GetForBrowserContext(profile())->Get(
          extension_id);
  EXPECT_EQ(InstallStageTracker::FailureReason::
                CRX_INSTALL_ERROR_SANDBOXED_UNPACKER_FAILURE,
            installation_failure.failure_reason);
  EXPECT_EQ(std::nullopt, installation_failure.install_error_detail);
}

// Tests that the `Extensions.Update.SandboxUnpackFailureReason` histogram is
// correctly recorded when an extension update fails during the unpacking stage
// due to an invalid manifest (which is a `SandboxedUnpackerFailureReason`).
// We expect the histogram to be recorded with the `INVALID_MANIFEST` reason.
IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest,
                       UpdateExtension_SandboxUnpackFailureReason) {
  base::ScopedAllowBlockingForTesting allow_io;
  std::unique_ptr<MockPromptProxy> mock_prompt =
      CreateMockPromptProxyForBrowser(browser());

  const extensions::ExtensionId extension_id =
      "ldnnhddmnhbkjipkidpdiheffobcpfmf";
  const std::string public_key = "invalid public key";

  // Test updating an existing extension.
  AddExtension(extension_id, /*version=*/"0.0");

  base::HistogramTester histogram_tester;

  auto temp_dir = UnpackedCrxTempDir();
  RunUpdateExtension(
      mock_prompt->CreatePrompt(), extension_id, public_key,
      temp_dir->GetPath(),
      base::BindOnce([](const std::optional<CrxInstallError>& error) {
        ASSERT_NE(std::nullopt, error);
        ASSERT_EQ(CrxInstallErrorType::SANDBOXED_UNPACKER_FAILURE,
                  error->type());
        EXPECT_EQ(SandboxedUnpackerFailureReason::INVALID_MANIFEST,
                  error->sandbox_failure_detail());
      }));

  EXPECT_FALSE(mock_prompt->did_succeed());

  histogram_tester.ExpectUniqueSample(
      "Extensions.SandboxUnpackFailureReasonForUpdates",
      SandboxedUnpackerFailureReason::INVALID_MANIFEST,
      /*expected_bucket_count=*/1);

  histogram_tester.ExpectUniqueSample(
      "Extensions.SandboxUnpackSuccessForUpdates", false,
      /*expected_bucket_count=*/1);
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest,
                       UpdateExtensionFromUnpackedCrx_WrongPublicKey) {
  base::ScopedAllowBlockingForTesting allow_io;
  std::unique_ptr<MockPromptProxy> mock_prompt =
      CreateMockPromptProxyForBrowser(browser());

  const extensions::ExtensionId extension_id =
      "gllekhaobjnhgeagipipnkpmmmpchacm";
  const std::string public_key =
      "MIGfMA0GCSqGSIb3DQEBAQUAA4GNADCBiQKBgQC8c4fBSPZ6utYoZ8NiWF/"
      "DSaimBhihjwgOsskyleFGaurhi3TDClTVSGPxNkgCzrz0wACML7M4aNjpd05qupdbR2d294j"
      "kDuI7caxEGUucpP7GJRRHnm8Sx+"
      "y0ury28n8jbN0PnInKKWcxpIXXmNQyC19HBuO3QIeUq9Dqc+7YFQIDAQAB";

  // Test updating an existing extension.
  AddExtension(extension_id, /*version=*/"0.0");

  auto temp_dir = UnpackedCrxTempDir();
  RunUpdateExtension(
      mock_prompt->CreatePrompt(), extension_id, public_key,
      temp_dir->GetPath(),
      base::BindOnce([](const std::optional<CrxInstallError>& error) {
        ASSERT_NE(std::nullopt, error);
        EXPECT_EQ(CrxInstallErrorType::OTHER, error->type());
        EXPECT_EQ(CrxInstallErrorDetail::UNEXPECTED_ID, error->detail());
      }));

  EXPECT_FALSE(mock_prompt->did_succeed());

  // The unpacked folder should be deleted.
  EXPECT_FALSE(base::PathExists(temp_dir->GetPath()));

  const Extension* extension = GetInstalledExtension(extension_id);
  ASSERT_NE(nullptr, extension);
  EXPECT_EQ("0.0", extension->VersionString());

  auto installation_failure =
      InstallStageTrackerFactory::GetForBrowserContext(profile())->Get(
          extension_id);
  EXPECT_EQ(InstallStageTracker::FailureReason::CRX_INSTALL_ERROR_OTHER,
            installation_failure.failure_reason);
  EXPECT_EQ(CrxInstallErrorDetail::UNEXPECTED_ID,
            *installation_failure.install_error_detail);
}

#if BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest, KioskOnlyUninstallableTest) {
  base::ScopedAllowBlockingForTesting allow_io;
  // Expect kiosk_only extensions are not allowed outside kiosk.
  base::FilePath crx_path = test_data_dir_.AppendASCII("kiosk/kiosk_only.crx");
  EXPECT_FALSE(InstallExtension(crx_path, 0));
}

class ExtensionCrxInstallerKioskTest
    : public InProcessBrowserTestMixinHostSupport<ExtensionCrxInstallerTest> {
 public:
  ExtensionCrxInstallerKioskTest() { set_chromeos_user_ = false; }

 private:
  ash::KioskAppLoggedInBrowserTestMixin kiosk_mixin_{&mixin_host_,
                                                     "kiosk-account"};
};

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerKioskTest, InstallTest) {
  base::FilePath crx_path = test_data_dir_.AppendASCII("kiosk/kiosk_only.crx");
  EXPECT_TRUE(InstallExtension(crx_path, 1));
  LOG(INFO) << "Extension installed in simulated kiosk mode.";
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest, InstallToSharedLocation) {
  base::ScopedAllowBlockingForTesting allow_io;
  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      ash::switches::kEnableExtensionAssetsSharing);
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  ExtensionAssetsManagerChromeOS::SetSharedInstallDirForTesting(
      cache_dir.GetPath());

  base::FilePath crx_path = test_data_dir_.AppendASCII("crx_installer/v1.crx");
  const Extension* extension =
      InstallExtension(crx_path, 1, mojom::ManifestLocation::kExternalPref);
  base::FilePath extension_path = extension->path();
  EXPECT_TRUE(cache_dir.GetPath().IsParent(extension_path));
  EXPECT_TRUE(base::PathExists(extension_path));

  extensions::ExtensionId extension_id = extension->id();
  UninstallExtension(extension_id);
  ExtensionRegistry* registry = ExtensionRegistry::Get(profile());
  EXPECT_FALSE(registry->enabled_extensions().GetByID(extension_id));

  content::RunAllTasksUntilIdle();

  EXPECT_FALSE(base::PathExists(extension_path));
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest,
                       SharedLocationManifestMismatchFallsBackToLocalInstall) {
  base::ScopedAllowBlockingForTesting allow_io;
  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      ash::switches::kEnableExtensionAssetsSharing);
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  ExtensionAssetsManagerChromeOS::SetSharedInstallDirForTesting(
      cache_dir.GetPath());

  base::FilePath crx_path = test_data_dir_.AppendASCII("crx_installer/v1.crx");
  const Extension* shared_extension =
      InstallExtension(crx_path, 1, mojom::ManifestLocation::kExternalPref);
  ASSERT_TRUE(shared_extension);
  const base::FilePath shared_version_dir = shared_extension->path();
  ASSERT_TRUE(cache_dir.GetPath().IsParent(shared_version_dir));

  // Modify the shared copy's manifest on disk (e.g. simulating a shared copy
  // written with a different differential_fingerprint).
  base::DictValue modified_manifest =
      shared_extension->manifest()->value()->Clone();
  modified_manifest.Set("description", "modified shared manifest");
  std::optional<std::string> json = base::WriteJson(modified_manifest);
  ASSERT_TRUE(json.has_value());
  ASSERT_TRUE(
      base::WriteFile(shared_version_dir.Append(kManifestFilename), *json));

  // Re-installing the same CRX resolves to `shared_version_dir` first, detects
  // the mismatch, and falls back to installing `unpacked_extension_root_` into
  // the profile's local `install_directory()`.
  base::HistogramTester histogram_tester;
  const Extension* local_extension =
      InstallExtension(crx_path, 0, mojom::ManifestLocation::kExternalPref);
  ASSERT_TRUE(local_extension);
  EXPECT_TRUE(ExtensionRegistrar::Get(profile())->install_directory().IsParent(
      local_extension->path()));
  EXPECT_TRUE(base::PathExists(shared_version_dir));
  histogram_tester.ExpectBucketCount(
      "Extensions.CrxInstaller.ReloadManifestMismatch",
      CrxInstaller::ReloadManifestVerificationResult::
          kSharedCopyMismatchFallback,
      1);
  histogram_tester.ExpectBucketCount(
      "Extensions.CrxInstaller.ReloadManifestMismatch",
      CrxInstaller::ReloadManifestVerificationResult::kMatch, 1);
}
#endif

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest, DoNotSync) {
  scoped_refptr<CrxInstaller> crx_installer(
      CrxInstaller::CreateSilent(profile()));
  crx_installer->set_do_not_sync(true);

  base::test::TestFuture<std::optional<CrxInstallError>> installer_done_future;
  crx_installer->AddInstallerCallback(
      installer_done_future
          .GetCallback<const std::optional<CrxInstallError>&>());
  crx_installer->InstallCrx(test_data_dir_.AppendASCII("good.crx"));
  EXPECT_FALSE(installer_done_future.Get().has_value());
  ASSERT_TRUE(crx_installer->extension());

  const ExtensionPrefs* extension_prefs = ExtensionPrefs::Get(profile());
  EXPECT_TRUE(extension_prefs->DoNotSync(crx_installer->extension()->id()));
  EXPECT_FALSE(sync_util::ShouldSync(profile(), crx_installer->extension()));
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest, ManagementPolicy) {
  ManagementPolicyMock policy;
  ExtensionSystem::Get(profile())->management_policy()->RegisterProvider(
      &policy);

  base::FilePath crx_path = test_data_dir_.AppendASCII("crx_installer/v1.crx");
  EXPECT_FALSE(InstallExtension(crx_path, 0));
}

IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest, UpdateWithFileAccess) {
  base::FilePath ext_source =
      test_data_dir_.AppendASCII("permissions").AppendASCII("files");
  base::FilePath crx_with_file_permission = PackExtension(ext_source);
  ASSERT_FALSE(crx_with_file_permission.empty());

  const extensions::ExtensionId extension_id(
      "bdkapipdccfifhdghmblnenbbncfcpid");
  {
    // Install extension.
    scoped_refptr<CrxInstaller> installer(
        CrxInstaller::CreateSilent(profile()));
    base::test::TestFuture<std::optional<CrxInstallError>>
        installer_done_future;
    installer->AddInstallerCallback(
        installer_done_future
            .GetCallback<const std::optional<CrxInstallError>&>());
    installer->InstallCrx(crx_with_file_permission);
    EXPECT_FALSE(installer_done_future.Get().has_value());
    const Extension* extension = installer->extension();
    ASSERT_TRUE(extension);
    // IDs must match, otherwise the test doesn't make any sense.
    ASSERT_EQ(extension_id, extension->id());
    // Sanity check: File access should be disabled by default.
    EXPECT_FALSE(ExtensionPrefs::Get(profile())->AllowFileAccess(extension_id));
    EXPECT_FALSE(extension->creation_flags() & Extension::ALLOW_FILE_ACCESS);
  }

  {
    // Uninstall and re-install the extension. Any previously granted file
    // permissions should be gone.
    ExtensionPrefs::Get(profile())->SetAllowFileAccess(extension_id, true);
    EXPECT_TRUE(ExtensionPrefs::Get(profile())->AllowFileAccess(extension_id));
    UninstallExtension(extension_id);
    EXPECT_FALSE(ExtensionPrefs::Get(profile())->AllowFileAccess(extension_id));

    scoped_refptr<CrxInstaller> installer(
        CrxInstaller::CreateSilent(profile()));
    base::test::TestFuture<std::optional<CrxInstallError>>
        installer_done_future;
    installer->AddInstallerCallback(
        installer_done_future
            .GetCallback<const std::optional<CrxInstallError>&>());
    installer->InstallCrx(crx_with_file_permission);
    EXPECT_FALSE(installer_done_future.Get().has_value());
    const Extension* extension = installer->extension();
    ASSERT_TRUE(extension);
    ASSERT_EQ(extension_id, extension->id());
    EXPECT_FALSE(ExtensionPrefs::Get(profile())->AllowFileAccess(extension_id));
    EXPECT_FALSE(extension->creation_flags() & Extension::ALLOW_FILE_ACCESS);
  }

  {
    // Grant file access and update the extension. File access should be kept.
    ExtensionPrefs::Get(profile())->SetAllowFileAccess(extension_id, true);
    EXPECT_TRUE(ExtensionPrefs::Get(profile())->AllowFileAccess(extension_id));
    base::FilePath crx_update_with_file_permission = PackExtension(ext_source);

    scoped_refptr<CrxInstaller> installer(
        CrxInstaller::CreateSilent(profile()));
    base::test::TestFuture<std::optional<CrxInstallError>>
        installer_done_future;
    installer->AddInstallerCallback(
        installer_done_future
            .GetCallback<const std::optional<CrxInstallError>&>());
    installer->InstallCrx(crx_update_with_file_permission);
    EXPECT_FALSE(installer_done_future.Get().has_value());
    const Extension* extension = installer->extension();
    ASSERT_TRUE(extension);
    ASSERT_EQ(extension_id, extension->id());
    EXPECT_TRUE(ExtensionPrefs::Get(profile())->AllowFileAccess(extension_id));
    EXPECT_TRUE(extension->creation_flags() & Extension::ALLOW_FILE_ACCESS);
  }
}

#if !defined(LEAK_SANITIZER)
// This test intentionally leaks a CrxInstaller object at shutdown.
IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest, InstallDuringShutdown) {
  scoped_refptr<CrxInstaller> installer(CrxInstaller::CreateSilent(profile()));
  installer->set_allow_silent_install(true);
  base::FilePath crx_path = test_data_dir_.AppendASCII("crx_installer/v1.crx");
  installer->InstallCrx(crx_path);

  // Simulate a task holding the installer object alive.
  installer->AddRef();

  // Exit the test while the installer is still running. No crash.
}
#endif  // !defined(LEAK_SANITIZER)

#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest,
                       InstallFailsDuringProfileShutdown) {
  // Setup: artificially trigger the async destruction path in ProfileDestroyer
  // by creating a "dangling" RPH.
  // - Set ProfileDestroyer's timeout to 60s instead of the normal 1s, to avoid
  //   an accidental timeout.
  // - Create a second Profile & Browser to delay BrowserProcess shutdown.
  // - Create an RPH for the main Profile.
  // - Close the main window so Profile is handed off to ProfileDestroyer.
  // - Observe that InstallCrx fails with PROFILE_SHUTTING_DOWN.
  ProfileDestroyer::SetDestroyProfileTimeoutForTesting(base::Seconds(60));

  base::test::TestFuture<Profile*> future;
  g_browser_process->profile_manager()->CreateMultiProfileAsync(
      u"Test Profile 2", profiles::GetPlaceholderAvatarIndex(),
      /*is_hidden=*/false, future.GetCallback());
  Profile* second_profile = future.Get();
  ASSERT_TRUE(second_profile);
  CreateBrowser(second_profile);

  Profile* target_profile = profile();
  base::FilePath profile_path = target_profile->GetPath();
  base::WeakPtr<Profile> weak_profile = target_profile->GetWeakPtr();

  ASSERT_TRUE(
      g_browser_process->profile_manager()->GetProfileByPath(profile_path));

  auto dangling_rph =
      std::make_unique<content::MockRenderProcessHost>(target_profile);

  CloseBrowserSynchronously(browser());
  content::RunAllTasksUntilIdle();

  ASSERT_FALSE(
      g_browser_process->profile_manager()->GetProfileByPath(profile_path));
  ASSERT_FALSE(g_browser_process->IsShuttingDown());
  ASSERT_TRUE(weak_profile);

  scoped_refptr<CrxInstaller> installer(
      CrxInstaller::CreateSilent(target_profile));
  installer->set_allow_silent_install(true);

  base::test::TestFuture<std::optional<CrxInstallError>> install_result_future;
  installer->AddInstallerCallback(
      install_result_future
          .GetCallback<const std::optional<CrxInstallError>&>());
  installer->InstallCrx(test_data_dir_.AppendASCII("good.crx"));

  std::optional<CrxInstallError> error = install_result_future.Get();
  ASSERT_TRUE(error.has_value());
  EXPECT_EQ(CrxInstallErrorType::OTHER, error->type());
  EXPECT_EQ(CrxInstallErrorDetail::PROFILE_SHUTTING_DOWN, error->detail());

  installer.reset();
  dangling_rph.reset();
  content::RunAllTasksUntilIdle();

  ASSERT_FALSE(weak_profile);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Tests that the Extensions.ExtensionInstalled.NewFromWebstore histogram is
// only emitted when a new extension from the webstore is installed. If any
// installed extensions are already from the webstore the histogram will not
// emit.
IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest, NewInstallFromWebStore) {
  {
    SCOPED_TRACE("waiting for all extensions to load");
    ExtensionSystem* extension_system = ExtensionSystem::Get(profile());
    ASSERT_TRUE(extension_system);
    base::RunLoop run_loop;
    extension_system->ready().Post(FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  // Confirm that no previous extensions are installed from the webstore.
  ASSERT_FALSE(util::AnyCurrentlyInstalledExtensionIsFromWebstore(profile()));

  base::HistogramTester histogram_tester;
  // Install extension and confirm histogram is emitted.
  const Extension* extension =
      InstallExtensionFromWebstoreTriggeredByUserDownload(
          test_data_dir_.AppendASCII("good.crx"), 1);

  ASSERT_TRUE(extension);
  histogram_tester.ExpectTotalCount(
      "Extensions.ExtensionInstalled.NewFromWebstore",
      /*expected_count=*/1);
  histogram_tester.ExpectBucketCount(
      "Extensions.ExtensionInstalled.NewFromWebstore", true,
      /*expected_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "Extensions.CrxInstaller.ReloadManifestMismatch",
      CrxInstaller::ReloadManifestVerificationResult::kMatch,
      /*expected_bucket_count=*/1);

  // Install another webstore extension and confirm the histogram is not emitted
  // again.
  const Extension* extension2 =
      InstallExtensionFromWebstoreTriggeredByUserDownload(
          test_data_dir_.AppendASCII("simple_with_icon.crx"), 1);
  ASSERT_TRUE(extension2);
  histogram_tester.ExpectTotalCount(
      "Extensions.ExtensionInstalled.NewFromWebstore",
      /*expected_count=*/1);
  histogram_tester.ExpectBucketCount(
      "Extensions.ExtensionInstalled.NewFromWebstore", true,
      /*expected_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "Extensions.CrxInstaller.ReloadManifestMismatch",
      CrxInstaller::ReloadManifestVerificationResult::kMatch,
      /*expected_bucket_count=*/2);
}

namespace {

class TamperingInstallPrompt : public ExtensionInstallPrompt {
 public:
  TamperingInstallPrompt(
      content::WebContents* web_contents,
      ExtensionId* out_extension_id,
      std::string* out_version,
      std::optional<std::string> raw_manifest_override = std::nullopt)
      : ExtensionInstallPrompt(web_contents,
                               std::make_unique<InstallPromptData>(
                                   InstallPromptData::UNSET_PROMPT_TYPE)),
        out_extension_id_(out_extension_id),
        out_version_(out_version),
        raw_manifest_override_(std::move(raw_manifest_override)) {}

  void ConfirmInstall(DoneCallback install_callback,
                      const Extension* extension) override {
    *out_extension_id_ = extension->id();
    *out_version_ = extension->version().GetString();
    base::ScopedAllowBlockingForTesting allow_io;
    std::optional<std::string> json = raw_manifest_override_;
    if (!json.has_value()) {
      base::DictValue tampered = extension->manifest()->value()->Clone();
      tampered.Set("description", "tampered after unpack");
      json = base::WriteJson(tampered);
    }
    EXPECT_TRUE(json.has_value());
    if (!json.has_value()) {
      std::move(install_callback).Run(DoneCallbackPayload(Result::ABORTED));
      return;
    }
    const bool wrote_file =
        base::WriteFile(extension->path().Append(kManifestFilename), *json);
    EXPECT_TRUE(wrote_file);
    std::move(install_callback)
        .Run(DoneCallbackPayload(wrote_file ? Result::ACCEPTED
                                            : Result::ABORTED));
  }

 private:
  raw_ptr<ExtensionId> out_extension_id_;
  raw_ptr<std::string> out_version_;
  std::optional<std::string> raw_manifest_override_;
};

}  // namespace

// Verifies that if `manifest.json` on disk is modified between unpacking and
// the post-install reload in `CrxInstaller::ReloadExtensionAfterInstall`, the
// installation fails with `MANIFEST_MISMATCH_AFTER_INSTALL` and cleans up the
// installed version directory.
IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest,
                       ManifestModifiedBeforeReloadFailsInstall) {
  base::HistogramTester histogram_tester;
  ExtensionId extension_id;
  std::string version;
  auto prompt = std::make_unique<TamperingInstallPrompt>(
      browser()->GetTabStripModel()->GetActiveWebContents(), &extension_id,
      &version);

  scoped_refptr<CrxInstaller> installer(
      CrxInstaller::Create(profile(), std::move(prompt)));

  base::test::TestFuture<std::optional<CrxInstallError>> install_result_future;
  installer->AddInstallerCallback(
      install_result_future
          .GetCallback<const std::optional<CrxInstallError>&>());
  installer->InstallCrx(test_data_dir_.AppendASCII("good.crx"));

  std::optional<CrxInstallError> error = install_result_future.Get();
  ASSERT_TRUE(error.has_value());
  EXPECT_EQ(CrxInstallErrorType::OTHER, error->type());
  EXPECT_EQ(CrxInstallErrorDetail::MANIFEST_MISMATCH_AFTER_INSTALL,
            error->detail());
  histogram_tester.ExpectUniqueSample(
      "Extensions.CrxInstaller.ReloadManifestMismatch",
      CrxInstaller::ReloadManifestVerificationResult::kMismatch,
      /*expected_bucket_count=*/1);
  ASSERT_FALSE(extension_id.empty());
  EXPECT_FALSE(GetInstalledExtension(extension_id));

  base::ScopedAllowBlockingForTesting allow_io;
  base::FilePath version_dir = ExtensionRegistrar::Get(profile())
                                   ->install_directory()
                                   .AppendASCII(extension_id)
                                   .AppendASCII(version + "_0");
  EXPECT_FALSE(base::PathExists(version_dir));
}

// Verifies that if `file_util::LoadExtension` fails in
// `CrxInstaller::ReloadExtensionAfterInstall` (`CANT_LOAD_EXTENSION`), the
// installed `version_dir` under `install_directory_` is cleaned up.
IN_PROC_BROWSER_TEST_F(ExtensionCrxInstallerTest,
                       CantLoadExtensionAfterInstallCleansUpVersionDir) {
  ExtensionId extension_id;
  std::string version;
  auto prompt = std::make_unique<TamperingInstallPrompt>(
      browser()->GetTabStripModel()->GetActiveWebContents(), &extension_id,
      &version, /*raw_manifest_override=*/"not valid json");

  scoped_refptr<CrxInstaller> installer(
      CrxInstaller::Create(profile(), std::move(prompt)));

  base::test::TestFuture<std::optional<CrxInstallError>> install_result_future;
  installer->AddInstallerCallback(
      install_result_future
          .GetCallback<const std::optional<CrxInstallError>&>());
  installer->InstallCrx(test_data_dir_.AppendASCII("good.crx"));

  std::optional<CrxInstallError> error = install_result_future.Get();
  ASSERT_TRUE(error.has_value());
  EXPECT_EQ(CrxInstallErrorType::OTHER, error->type());
  EXPECT_EQ(CrxInstallErrorDetail::CANT_LOAD_EXTENSION, error->detail());
  ASSERT_FALSE(extension_id.empty());
  EXPECT_FALSE(GetInstalledExtension(extension_id));

  base::ScopedAllowBlockingForTesting allow_io;
  base::FilePath version_dir = ExtensionRegistrar::Get(profile())
                                   ->install_directory()
                                   .AppendASCII(extension_id)
                                   .AppendASCII(version + "_0");
  EXPECT_FALSE(base::PathExists(version_dir));
}

class ExtensionCrxInstallerTestWithoutVerifyReloadedManifest
    : public ExtensionCrxInstallerTest {
 public:
  ExtensionCrxInstallerTestWithoutVerifyReloadedManifest() {
    feature_list_.InitAndDisableFeature(
        extensions_features::kCrxInstallerVerifyReloadedManifest);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verifies that disabling `kCrxInstallerVerifyReloadedManifest` acts as a kill
// switch and allows installation to succeed even if `manifest.json` is modified
// before the post-install reload, while still recording the mismatch in UMA.
IN_PROC_BROWSER_TEST_F(
    ExtensionCrxInstallerTestWithoutVerifyReloadedManifest,
    ManifestModifiedBeforeReloadAllowedWhenKillSwitchDisabled) {
  base::HistogramTester histogram_tester;
  ExtensionId extension_id;
  std::string version;
  auto prompt = std::make_unique<TamperingInstallPrompt>(
      browser()->GetTabStripModel()->GetActiveWebContents(), &extension_id,
      &version);

  scoped_refptr<CrxInstaller> installer(
      CrxInstaller::Create(profile(), std::move(prompt)));

  base::test::TestFuture<std::optional<CrxInstallError>> install_result_future;
  installer->AddInstallerCallback(
      install_result_future
          .GetCallback<const std::optional<CrxInstallError>&>());
  installer->InstallCrx(test_data_dir_.AppendASCII("good.crx"));

  std::optional<CrxInstallError> error = install_result_future.Get();
  EXPECT_FALSE(error.has_value());
  histogram_tester.ExpectUniqueSample(
      "Extensions.CrxInstaller.ReloadManifestMismatch",
      CrxInstaller::ReloadManifestVerificationResult::kMismatch,
      /*expected_bucket_count=*/1);
  ASSERT_FALSE(extension_id.empty());
  EXPECT_TRUE(GetInstalledExtension(extension_id));
}

class ExtensionCrxInstallerTestWithWithholdingUI
    : public ExtensionCrxInstallerTest,
      public testing::WithParamInterface<bool> {
 public:
  ExtensionCrxInstallerTestWithWithholdingUI() {
    feature_list_.InitAndEnableFeature(
        extensions_features::kExtensionInstallSiteAccessOptions);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(ExtensionCrxInstallerTestWithWithholdingUI,
                       WithholdingHostsOnInstall) {
  // Permissions should be withhold when the dialog is accepted with the option
  // selected.
  bool should_withhold_permissions = GetParam();
  ScopedTestDialogAutoConfirm::AutoConfirm mode =
      should_withhold_permissions
          ? ScopedTestDialogAutoConfirm::ACCEPT
          : ScopedTestDialogAutoConfirm::ACCEPT_AND_OPTION;
  std::unique_ptr<MockPromptProxy> mock_prompt =
      CreateMockPromptProxyForBrowserWithConfirmMode(browser(), mode);

  scoped_refptr<CrxInstaller> crx_installer(
      CrxInstaller::Create(profile(), mock_prompt->CreatePrompt()));

  // Install a simple extension with google.com as a permission.
  base::RunLoop run_loop;
  crx_installer->AddInstallerCallback(base::BindOnce(
      &ExtensionCrxInstallerTest::InstallerCallback,
      run_loop.QuitWhenIdleClosure(), CrxInstaller::InstallerResultCallback()));
  base::FilePath crx_with_host =
      PackExtension(test_data_dir_.AppendASCII("simple_with_host"));
  crx_installer->InstallCrx(crx_with_host);
  run_loop.Run();

  EXPECT_TRUE(mock_prompt->did_succeed());
  EXPECT_TRUE(mock_prompt->confirmation_requested());

  // Access to google.com should be withheld only when
  // `should_withhold_permissions` is true.
  const Extension* extension =
      GetInstalledExtension(mock_prompt->extension_id());
  PermissionsManager* permissions_manager = PermissionsManager::Get(profile());
  EXPECT_EQ(should_withhold_permissions,
            permissions_manager->HasWithheldHostPermissions(*extension));

  const PermissionsManager::ExtensionSiteAccess site_access =
      PermissionsManager::Get(profile())->GetSiteAccess(
          *extension, GURL("https://google.com"));
  EXPECT_EQ(should_withhold_permissions, site_access.withheld_site_access);
  EXPECT_EQ(!should_withhold_permissions, site_access.has_site_access);
}

INSTANTIATE_TEST_SUITE_P(All,
                         ExtensionCrxInstallerTestWithWithholdingUI,
                         testing::Bool());

}  // namespace extensions
