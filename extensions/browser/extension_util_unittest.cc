// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/extension_util.h"

#include <optional>

#include "base/memory/ref_counted.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/test/scoped_command_line.h"
#include "base/values.h"
#include "build/android_buildflags.h"
#include "build/build_config.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_content_client_initializer.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_contents_tester.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extensions_test.h"
#include "extensions/browser/process_map.h"
#include "extensions/browser/url_request_util.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_paths.h"
#include "extensions/common/extension_set.h"
#include "net/base/net_errors.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/mojom/fetch_api.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "extensions/common/constants.h"
#endif

namespace extensions {
namespace {
// Returns a barebones test Extension object with the given name.
static scoped_refptr<const Extension> CreateExtension(const std::string& name) {
  base::FilePath path;
  base::PathService::Get(DIR_TEST_DATA, &path);

  return ExtensionBuilder(name).SetPath(path.AppendASCII(name)).Build();
}
}  // namespace

// Tests that extension URLs are properly mapped to local file paths.
TEST(ExtensionUtilTest, MapUrlToLocalFilePath) {
  scoped_refptr<const Extension> app(CreateExtension("platform_app"));
  ExtensionSet extensions;
  extensions.Insert(app);

  // Non-extension URLs don't map to anything.
  base::FilePath non_extension_path;
  GURL non_extension_url("http://not-an-extension.com/");
  EXPECT_FALSE(util::MapUrlToLocalFilePath(&extensions, non_extension_url,
                                           false, &non_extension_path));
  EXPECT_TRUE(non_extension_path.empty());

  // Valid resources return a valid path.
  base::FilePath valid_path;
  GURL valid_url = app->GetResourceURL("manifest.json");
  EXPECT_TRUE(util::MapUrlToLocalFilePath(
      &extensions, valid_url, true /* use_blocking_api */, &valid_path));
  EXPECT_FALSE(valid_path.empty());

  // A file must exist to be mapped to a path using the blocking API.
  base::FilePath does_not_exist_path;
  GURL does_not_exist_url = app->GetResourceURL("does-not-exist.html");
  EXPECT_FALSE(util::MapUrlToLocalFilePath(&extensions, does_not_exist_url,
                                           true /* use_blocking_api */,
                                           &does_not_exist_path));
  EXPECT_TRUE(does_not_exist_path.empty());

  // A file does not need to exist to be mapped to a path with the non-blocking
  // API. This avoids hitting the disk to see if it exists.
  EXPECT_TRUE(util::MapUrlToLocalFilePath(&extensions, does_not_exist_url,
                                          false /* use_blocking_api */,
                                          &does_not_exist_path));
  EXPECT_FALSE(does_not_exist_path.empty());
}

// TODO(https://crbug.com/356905053):Strict site isolation is not enabled on
// Android, so this test is disabled on desktop android.
#if BUILDFLAG(IS_DESKTOP_ANDROID)
#define MAYBE_ExtensionIdForSiteInstance DISABLED_ExtensionIdForSiteInstance
#else
#define MAYBE_ExtensionIdForSiteInstance ExtensionIdForSiteInstance
#endif
TEST(ExtensionUtilTest, MAYBE_ExtensionIdForSiteInstance) {
  content::BrowserTaskEnvironment test_environment;
  content::TestBrowserContext test_context;

  // Extension.
  const ExtensionId kExtensionId1(32, 'a');
  scoped_refptr<content::SiteInstance> extension_site_instance =
      content::SiteInstance::CreateForURL(
          &test_context, Extension::GetBaseURLFromExtensionId(kExtensionId1));
  EXPECT_EQ(kExtensionId1,
            util::GetExtensionIdForSiteInstance(*extension_site_instance));

  // GuestView.
  const ExtensionId kExtensionId2(32, 'b');
  scoped_refptr<content::SiteInstance> guest_site_instance =
      content::SiteInstance::CreateForGuest(
          &test_context,
          content::StoragePartitionConfig::Create(&test_context, kExtensionId2,
                                                  "fake_storage_partition_id",
                                                  true /* in_memory */));
  EXPECT_EQ(kExtensionId2,
            util::GetExtensionIdForSiteInstance(*guest_site_instance));

  // Http.
  scoped_refptr<content::SiteInstance> https_site_instance =
      content::SiteInstance::CreateForURL(&test_context,
                                          GURL("https://example.com"));
  EXPECT_EQ("", util::GetExtensionIdForSiteInstance(*https_site_instance));
}

// Verifies that `util::GetURLForExtensionPermissionCheck` returns an empty
// `GURL` when passed a null `content::RenderFrameHost*`.
TEST_F(ExtensionsTest, GetURLForExtensionPermissionCheck_Null) {
  content::RenderFrameHost* null_rfh = nullptr;
  EXPECT_TRUE(util::GetURLForExtensionPermissionCheck(null_rfh).is_empty());
}

// Verifies that `util::GetURLForExtensionPermissionCheck` returns an empty
// `GURL` when passed an uncommitted initial frame.
TEST_F(ExtensionsTest, GetURLForExtensionPermissionCheck_Uncommitted) {
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(browser_context(),
                                                        /*instance=*/nullptr);
  content::RenderFrameHost* main_rfh = web_contents->GetPrimaryMainFrame();
  EXPECT_TRUE(util::GetURLForExtensionPermissionCheck(main_rfh).is_empty());
}

// Verifies that `util::GetURLForExtensionPermissionCheck` returns the committed
// `GURL` for a valid main frame navigation, and returns an empty `GURL` when
// the main frame fails to navigate and commits an error document.
TEST_F(ExtensionsTest, GetURLForExtensionPermissionCheck_MainFrame) {
  // Create a test `content::WebContents`.
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(browser_context(),
                                                        /*instance=*/nullptr);
  content::RenderFrameHost* main_rfh = web_contents->GetPrimaryMainFrame();

  // Simulate a successful navigation to a valid webpage in the main frame.
  const GURL kValidUrl("https://example.com/page.html");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents.get(),
                                                             kValidUrl);

  // Verify that a committed valid navigation in the main frame returns the
  // committed `GURL`.
  EXPECT_EQ(kValidUrl, util::GetURLForExtensionPermissionCheck(main_rfh));

  // Simulate a failed navigation in the main frame resulting in a top-level
  // error document.
  const GURL kFailedUrl("https://example.com/error.html");
  content::RenderFrameHost* error_rfh =
      content::NavigationSimulator::NavigateAndFailFromBrowser(
          web_contents.get(), kFailedUrl, net::ERR_FAILED);
  ASSERT_TRUE(error_rfh);

  // Verify that a top-level error document returns an empty `GURL` instead of
  // the failed destination target URL.
  EXPECT_TRUE(util::GetURLForExtensionPermissionCheck(error_rfh).is_empty());
}

// Verifies that `util::GetURLForExtensionPermissionCheck` returns the committed
// `GURL` for a valid child subframe, returns an empty `GURL` for an uncommitted
// child subframe, and returns an empty `GURL` when the child subframe fails to
// navigate and commits a subframe error document.
TEST_F(ExtensionsTest, GetURLForExtensionPermissionCheck_Subframe) {
  // Create a test `content::WebContents` with a committed main frame.
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(browser_context(),
                                                        /*instance=*/nullptr);
  const GURL kParentUrl("https://example.com/parent.html");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents.get(),
                                                             kParentUrl);
  content::RenderFrameHost* main_rfh = web_contents->GetPrimaryMainFrame();

  // Create a child subframe inside the main frame.
  content::RenderFrameHost* child_rfh =
      content::RenderFrameHostTester::For(main_rfh)->AppendChild("child_frame");
  ASSERT_TRUE(child_rfh);

  // Verify that an uncommitted child subframe returns an empty `GURL`.
  EXPECT_TRUE(util::GetURLForExtensionPermissionCheck(child_rfh).is_empty());

  // Simulate a successful committed navigation in the child subframe.
  const GURL kValidChildUrl("https://example.com/child.html");
  content::NavigationSimulator::NavigateAndCommitFromDocument(kValidChildUrl,
                                                              child_rfh);

  // Verify that a committed valid navigation in the child subframe returns the
  // child subframe's committed `GURL`.
  EXPECT_EQ(kValidChildUrl, util::GetURLForExtensionPermissionCheck(child_rfh));

  // Simulate a failed navigation in the child subframe resulting in a subframe
  // error document.
  const GURL kFailedChildUrl("https://example.com/child_error.html");
  content::RenderFrameHost* error_child_rfh =
      content::NavigationSimulator::NavigateAndFailFromDocument(
          kFailedChildUrl, net::ERR_FAILED, child_rfh);
  ASSERT_TRUE(error_child_rfh);

  // Verify that a child subframe error document returns an empty `GURL` instead
  // of the failed child navigation target URL.
  EXPECT_TRUE(
      util::GetURLForExtensionPermissionCheck(error_child_rfh).is_empty());
}

TEST(ExtensionUtilTest, IsAlwaysIncognitoEnabled) {
  scoped_refptr<const Extension> internal_extension =
      ExtensionBuilder("internal")
          .SetLocation(mojom::ManifestLocation::kInternal)
          .Build();
  EXPECT_FALSE(util::IsAlwaysIncognitoEnabled(internal_extension.get()));

  scoped_refptr<const Extension> policy_extension =
      ExtensionBuilder("policy")
          .SetLocation(mojom::ManifestLocation::kExternalPolicyDownload)
          .Build();
  EXPECT_FALSE(util::IsAlwaysIncognitoEnabled(policy_extension.get()));

  scoped_refptr<const Extension> component_extension =
      ExtensionBuilder("component")
          .SetLocation(mojom::ManifestLocation::kComponent)
          .Build();
  EXPECT_TRUE(util::IsAlwaysIncognitoEnabled(component_extension.get()));

  scoped_refptr<const Extension> external_component_extension =
      ExtensionBuilder("external_component")
          .SetLocation(mojom::ManifestLocation::kExternalComponent)
          .Build();
  EXPECT_TRUE(
      util::IsAlwaysIncognitoEnabled(external_component_extension.get()));

  scoped_refptr<const Extension> not_allowed_component_extension =
      ExtensionBuilder("not_allowed_component")
          .SetLocation(mojom::ManifestLocation::kComponent)
          .SetManifestKey("incognito", "not_allowed")
          .Build();
  EXPECT_FALSE(
      util::IsAlwaysIncognitoEnabled(not_allowed_component_extension.get()));

  scoped_refptr<const Extension> login_screen_extension =
      ExtensionBuilder("login_screen")
          .SetLocation(mojom::ManifestLocation::kExternalPolicyDownload)
          .AddFlags(Extension::FOR_LOGIN_SCREEN)
          .Build();
  EXPECT_TRUE(util::IsAlwaysIncognitoEnabled(login_screen_extension.get()));

#if BUILDFLAG(IS_CHROMEOS)
  scoped_refptr<const Extension> signin_profile_test_extension =
      ExtensionBuilder("signin_profile_test")
          .SetID(extension_misc::kSigninProfileTestExtensionId)
          .SetLocation(mojom::ManifestLocation::kInternal)
          .Build();
  EXPECT_TRUE(
      util::IsAlwaysIncognitoEnabled(signin_profile_test_extension.get()));
#endif
}

TEST_F(ExtensionsTest, PdfProcessExcludedFromExtensionPrivileges) {
  // Ensure strict site isolation is enabled on platforms (e.g., Desktop
  // Android) where it is off by default so extension SiteInstances receive an
  // extension site URL.
  base::test::ScopedCommandLine scoped_command_line;
  content::IsolateAllSitesForTesting(
      scoped_command_line.GetProcessCommandLine());

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("pdf_isolation_test")
          .SetManifestVersion(3)
          .SetManifestKey(
              "web_accessible_resources",
              base::ListValue().Append(
                  base::DictValue()
                      .Set("resources", base::ListValue().Append("scoped.txt"))
                      .Set("extension_ids", base::ListValue().Append("*"))))
          .Build();
  ASSERT_TRUE(extension);
  ExtensionRegistry::Get(browser_context())->AddEnabled(extension);

  // Verify SanitizeInitiatorOriginForPdfProcess() strips extension origins and
  // opaque origins with extension precursors, while leaving others intact.
  const url::Origin ext_origin = extension->origin();
  const url::Origin opaque_ext_origin = ext_origin.DeriveNewOpaqueOrigin();
  const url::Origin web_origin = url::Origin::Create(GURL("https://a.example"));

  const std::optional<url::Origin> sanitized_ext =
      util::SanitizeInitiatorOriginForPdfProcess(ext_origin);
  ASSERT_TRUE(sanitized_ext.has_value());
  EXPECT_TRUE(sanitized_ext->opaque());
  EXPECT_FALSE(sanitized_ext->GetTupleOrPrecursorTupleIfOpaque().IsValid());

  const std::optional<url::Origin> sanitized_opaque =
      util::SanitizeInitiatorOriginForPdfProcess(opaque_ext_origin);
  ASSERT_TRUE(sanitized_opaque.has_value());
  EXPECT_TRUE(sanitized_opaque->opaque());
  EXPECT_FALSE(sanitized_opaque->GetTupleOrPrecursorTupleIfOpaque().IsValid());

  EXPECT_EQ(web_origin, util::SanitizeInitiatorOriginForPdfProcess(web_origin));
  EXPECT_EQ(std::nullopt,
            util::SanitizeInitiatorOriginForPdfProcess(std::nullopt));

  // Navigate a test WebContents to the extension's URL so its SiteInstance and
  // MockRenderProcessHost start out as a normal extension frame.
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(browser_context(),
                                                        /*instance=*/nullptr);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents.get(), extension->GetResourceURL("page.html"));
  content::RenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();
  auto* rph = static_cast<content::MockRenderProcessHost*>(rfh->GetProcess());
  content::SiteInstance* site_instance = rfh->GetSiteInstance();

  ExtensionSet extensions;
  extensions.Insert(extension);
  ProcessMap* process_map = ProcessMap::Get(browser_context());
  auto check_resource_load = [&](const std::string& path,
                                 const url::Origin& initiator) {
    network::ResourceRequest request;
    request.url = extension->GetResourceURL(path);
    request.request_initiator = initiator;
    bool allowed = false;
    url_request_util::AllowCrossRendererResourceLoad(
        request, network::mojom::RequestDestination::kEmpty,
        ui::PAGE_TRANSITION_LINK, rph->GetID(), /*is_incognito=*/false,
        extension.get(), extensions, *process_map, /*upstream_url=*/GURL(),
        &allowed);
    return allowed;
  };

  // Positive control: before marking the process as PDF, extension checks pass.
  EXPECT_FALSE(util::IsPdfProcess(rph->GetID()));
  EXPECT_EQ(extension->id(),
            util::GetExtensionIdForSiteInstance(*site_instance));
  EXPECT_EQ(extension->id(), util::GetExtensionIdFromFrame(rfh));
  EXPECT_TRUE(util::CanRendererHostExtensionOrigin(
      rph->GetDeprecatedID(), extension->id(), /*is_sandboxed=*/false));
  EXPECT_TRUE(util::CanRendererActOnBehalfOfExtension(
      extension->id(), rfh, *rph, /*include_user_scripts=*/false));
  EXPECT_TRUE(check_resource_load("private.txt", opaque_ext_origin));
  EXPECT_TRUE(check_resource_load("scoped.txt", ext_origin));

  // Once marked as a dedicated PDF content process, all extension privileges
  // and resource load bypasses must be denied.
  rph->SetIsPdf(true);
  EXPECT_TRUE(util::IsPdfProcess(rph->GetID()));
  EXPECT_TRUE(util::GetExtensionIdForSiteInstance(*site_instance).empty());
  EXPECT_TRUE(util::GetExtensionIdFromFrame(rfh).empty());
  EXPECT_FALSE(util::CanRendererHostExtensionOrigin(
      rph->GetDeprecatedID(), extension->id(), /*is_sandboxed=*/false));
  EXPECT_FALSE(util::CanRendererActOnBehalfOfExtension(
      extension->id(), rfh, *rph, /*include_user_scripts=*/false));
  EXPECT_FALSE(util::CanRendererActOnBehalfOfExtension(
      ExtensionId(), rfh, *rph, /*include_user_scripts=*/false));
  EXPECT_FALSE(check_resource_load("private.txt", opaque_ext_origin));
  EXPECT_FALSE(check_resource_load("scoped.txt", ext_origin));

  // Guest helper allows webview-accessible owner resources for normal guest
  // processes, but denies them for dedicated PDF content processes.
  scoped_refptr<const Extension> webview_app =
      ExtensionBuilder("webview_app", ExtensionBuilder::Type::PLATFORM_APP)
          .AddAPIPermission("webview")
          .SetManifestKey(
              "webview",
              base::DictValue().Set(
                  "partitions",
                  base::ListValue().Append(
                      base::DictValue()
                          .Set("name", "p")
                          .Set("accessible_resources",
                               base::ListValue().Append("private.txt")))))
          .Build();
  ASSERT_TRUE(webview_app);
  bool allowed = false;
  EXPECT_TRUE(url_request_util::AllowCrossRendererResourceLoadHelper(
      /*is_guest=*/true, webview_app.get(), webview_app.get(),
      /*partition_id=*/"p", "/private.txt", ui::PAGE_TRANSITION_LINK,
      /*is_pdf_process=*/false, &allowed));
  EXPECT_TRUE(allowed);

  EXPECT_TRUE(url_request_util::AllowCrossRendererResourceLoadHelper(
      /*is_guest=*/true, webview_app.get(), webview_app.get(),
      /*partition_id=*/"p", "/private.txt", ui::PAGE_TRANSITION_LINK,
      /*is_pdf_process=*/true, &allowed));
  EXPECT_FALSE(allowed);
}

}  // namespace extensions
