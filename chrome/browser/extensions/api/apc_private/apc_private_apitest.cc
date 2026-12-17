// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>
#include <utility>

#include "base/check.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "base/version_info/channel.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/extension_apitest.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "components/sync/model/string_ordinal.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_devtools_protocol_client.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_system.h"
#include "extensions/browser/extension_user_script_loader.h"
#include "extensions/browser/permissions/permissions_updater.h"
#include "extensions/browser/user_script_manager.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/features/feature_channel.h"
#include "extensions/common/manifest_handlers/content_scripts_handler.h"
#include "extensions/common/mojom/manifest.mojom-shared.h"
#include "extensions/test/result_catcher.h"
#include "extensions/test/test_content_script_load_waiter.h"
#include "extensions/test/test_extension_dir.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/devtools/devtools_window_testing.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace extensions {
namespace {

// The debugging extension's public key gives the positive tests its real ID.
constexpr char kApcDebuggingExtensionKey[] =
    "MIIBIjANBgkqhkiG9w0BAQEFAAOCAQ8AMIIBCgKCAQEArsX3uGAGs3YzPKnM5Q5IWEPY"
    "wyO/Ec5EYPICT+wyZSCFrl8riHe5IoNveDOCol1p/I5tRcJdoOLBWfc8V8KGca67T4ao"
    "QbdJ+TrdkVQZRLjT+XUJzRdHaW2Ifk2U+MKRL/HLssw1n4CfehpXoINBo1M+b2n41zH"
    "9n2X2qf0g8Zp3FvaJeKzTgZh15WpymmF89s+hQ7s5dzIMqsDVS3Pzn3P/uJsHOkiKP5"
    "K8PvDcbuLevhs2vb6/9uR/jBMyQb28RjLV/7Po62+u5h9bTH2ukv0rkRXk3IwhNoFMV"
    "uM5brm/mhCeSCnffNyn+DIMRMb2hoBZ83PF+SqLAW4Jf4upiQIDAQAB";
constexpr char kChannelError[] = "API access not allowed on this channel.";

struct AccessCase {
  const char* name;
  version_info::Channel channel = version_info::Channel::DEV;
  bool enable_apc_flag = true;
  bool use_debugging_key = false;
  bool from_webstore = false;
  bool incognito_target = false;
  bool apc_available = true;
  const char* snapshot_error = nullptr;
  const char* node_error = nullptr;
};

constexpr AccessCase kAccessCases[] = {
    {.name = "Allowed", .use_debugging_key = true},
    {.name = "StableChannel",
     .channel = version_info::Channel::STABLE,
     .use_debugging_key = true,
     .from_webstore = true},
    {.name = "UnpackedOnStableChannel",
     .channel = version_info::Channel::STABLE,
     .use_debugging_key = true,
     .snapshot_error = kChannelError,
     .node_error = kChannelError},
    {.name = "NotAllowlisted", .apc_available = false},
    {.name = "FlagDisabled",
     .channel = version_info::Channel::STABLE,
     .enable_apc_flag = false,
     .use_debugging_key = true,
     .from_webstore = true,
     .apc_available = false},
    {.name = "IncognitoTarget",
     .use_debugging_key = true,
     .incognito_target = true,
     .snapshot_error = "Invalid target tab passed in.",
     .node_error = "Incognito profile not supported."},
};

class ApcPrivateApiTest : public ExtensionApiTest,
                          public testing::WithParamInterface<AccessCase> {
 protected:
  void SetUp() override {
    if (GetParam().enable_apc_flag) {
      feature_list_.InitAndEnableFeature(
          extensions_features::kApiApcPrivateForTesting);
    } else {
      feature_list_.InitAndDisableFeature(
          extensions_features::kApiApcPrivateForTesting);
    }
    ExtensionApiTest::SetUp();
  }

  void RunTest(bool node_access, bool devtools = false);
  bool LoadTestExtension(const base::FilePath& unpacked_path,
                         const base::DictValue& manifest);

  ScopedCurrentChannel channel_{GetParam().channel};
  base::test::ScopedFeatureList feature_list_;
};

bool ApcPrivateApiTest::LoadTestExtension(const base::FilePath& unpacked_path,
                                          const base::DictValue& manifest) {
  const AccessCase& param = GetParam();
  const bool expect_permission_warning = !param.apc_available;
  if (!param.from_webstore) {
    const Extension* extension = LoadExtension(
        unpacked_path, {.allow_in_incognito = param.incognito_target,
                        .ignore_manifest_warnings = expect_permission_warning});
    if (!extension) {
      return false;
    }
    EXPECT_EQ(expect_permission_warning,
              !extension->install_warnings().empty());
    return true;
  }
  CHECK(!param.incognito_target);
  // ChromeTestExtensionLoader cannot stamp FROM_WEBSTORE without re-packing
  // under a fresh temporary signing key, which would change the extension ID
  // away from kApcDebuggingExtensionKey.
  base::ScopedAllowBlockingForTesting allow_blocking;
  std::u16string create_error;
  scoped_refptr<const Extension> store_extension =
      Extension::Create(unpacked_path, mojom::ManifestLocation::kInternal,
                        manifest, Extension::FROM_WEBSTORE, &create_error);
  if (!store_extension) {
    ADD_FAILURE() << create_error;
    return false;
  }
  EXPECT_EQ(expect_permission_warning,
            !store_extension->install_warnings().empty());
  PermissionsUpdater updater(profile());
  updater.InitializePermissions(store_extension.get());
  updater.GrantActivePermissions(store_extension.get());
  extension_registrar()->OnExtensionInstalled(
      store_extension.get(), syncer::StringOrdinal::CreateInitialOrdinal());
  UserScriptManager* user_script_manager =
      ExtensionSystem::Get(profile())->user_script_manager();
  if (user_script_manager &&
      !ContentScriptsInfo::GetContentScripts(store_extension.get()).empty()) {
    ExtensionUserScriptLoader* loader =
        user_script_manager->GetUserScriptLoaderForExtension(
            store_extension->id());
    if (!loader->HasLoadedScripts()) {
      ContentScriptLoadWaiter(loader).Wait();
    }
  }
  return true;
}

void ApcPrivateApiTest::RunTest(bool node_access, bool devtools) {
  const AccessCase& param = GetParam();
  const char* expected_error =
      node_access ? param.node_error : param.snapshot_error;
  const bool check_frame_documents =
      node_access && !devtools && param.apc_available && !expected_error;
  // DOM node IDs are renderer-local. Keep the frame-document checks in one
  // renderer, including when OriginKeyedProcessesByDefault is enabled.
  const char* page_path = check_frame_documents
                              ? "/set-header?Origin-Agent-Cluster: ?0"
                              : "/simple.html";
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL page_url = embedded_test_server()->GetURL(page_path);
  // An incognito-enabled extension must not capture incognito tabs or resolve
  // nodes in their content-script worlds.
  content::WebContents* contents = nullptr;
  if (param.incognito_target) {
    contents = PlatformOpenURLOffTheRecord(profile(), page_url);
    ASSERT_TRUE(contents);
  } else {
    contents = GetActiveWebContents();
    ASSERT_TRUE(contents);
    ASSERT_TRUE(NavigateToURL(contents, page_url));
  }
  ASSERT_TRUE(content::ExecJs(
      contents, "document.body.textContent = 'APC snapshot browser test';"));
  if (!node_access && param.apc_available && !expected_error) {
    content::WaitForCopyableViewInWebContents(contents);
  }

  net::EmbeddedTestServer other_origin;
  if (check_frame_documents) {
    // A different port gives a cross-origin frame in the same site. All three
    // documents opt out of origin-keyed clustering so they share a renderer.
    // IDs from both child documents must remain inaccessible to the parent.
    other_origin.AddDefaultHandlers();
    ASSERT_TRUE(other_origin.Start());
    ASSERT_TRUE(content::ExecJs(
        contents, content::JsReplace(R"(
      Promise.all([location.href, $1].map(url => new Promise(resolve => {
        const frame = document.createElement('iframe');
        frame.onload = resolve;
        frame.src = url;
        document.body.append(frame);
      })))
    )",
                                     other_origin.GetURL(page_path))));
    auto* main_frame = contents->GetPrimaryMainFrame();
    for (int i = 0; i < 2; ++i) {
      auto* child_frame = content::ChildFrameAt(main_frame, i);
      ASSERT_TRUE(child_frame);
      ASSERT_EQ(main_frame->GetProcess(), child_frame->GetProcess());
    }
  }

  base::DictValue config;
  if (check_frame_documents) {
    // DevTools exposes pseudo-element IDs, but extensions must not receive
    // wrappers for these internal nodes, either alone or within a batch.
    ASSERT_TRUE(content::ExecJs(contents, R"(
      const style = document.createElement('style');
      style.textContent = 'body::before { content: "pseudo"; }';
      document.head.append(style);
      void document.body.offsetTop;
    )"));
    content::TestDevToolsProtocolClient client;
    client.AttachToWebContents(contents);
    // The client does not detach on destruction. Also detach after a failed
    // assertion so shutdown cannot call back into a destroyed test client.
    base::ScopedClosureRunner detach_client(base::BindOnce(
        &content::TestDevToolsProtocolClient::DetachProtocolClient,
        base::Unretained(&client)));
    const auto* document = client.SendCommandSync("DOM.getDocument");
    ASSERT_TRUE(document);
    auto root_id = document->FindIntByDottedPath("root.nodeId");
    ASSERT_TRUE(root_id);
    base::DictValue query;
    query.Set("nodeId", *root_id);
    query.Set("selector", "body");
    const auto* body =
        client.SendCommandSync("DOM.querySelector", std::move(query));
    ASSERT_TRUE(body);
    auto body_id = body->FindInt("nodeId");
    ASSERT_TRUE(body_id);
    base::DictValue describe;
    describe.Set("nodeId", *body_id);
    const auto* description =
        client.SendCommandSync("DOM.describeNode", std::move(describe));
    ASSERT_TRUE(description);
    const auto* pseudos =
        description->FindListByDottedPath("node.pseudoElements");
    ASSERT_TRUE(pseudos);
    ASSERT_EQ(1u, pseudos->size());
    auto pseudo_id = (*pseudos)[0].GetDict().FindInt("backendNodeId");
    ASSERT_TRUE(pseudo_id);
    config.Set("pseudoNodeId", *pseudo_id);
  }
  config.Set("apcAvailable", param.apc_available);
  config.Set("nodeAccess", node_access);
  config.Set("devtools", devtools);
  config.Set("tabId", ExtensionTabUtil::GetTabId(contents));
  if (expected_error) {
    config.Set("expectedError", expected_error);
  }
  const std::string custom_arg = base::WriteJson(config).value();

  const base::FilePath source_dir = test_data_dir_.AppendASCII("apc_private");
  std::string manifest_json;
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::ReadFileToString(source_dir.AppendASCII("manifest.json"),
                                       &manifest_json));
  }
  auto manifest =
      base::JSONReader::ReadDict(manifest_json, base::JSON_PARSE_RFC);
  ASSERT_TRUE(manifest);
  if (param.use_debugging_key) {
    manifest->Set("key", kApcDebuggingExtensionKey);
  }
  TestExtensionDir extension_dir;
  extension_dir.CopyFileTo(source_dir.AppendASCII("test.js"),
                           FILE_PATH_LITERAL("test.js"));
  if (devtools) {
    // Use the same extension key and JS checks as the content-script test.
    // A blank content script establishes the isolated world before DevTools
    // evaluates in it, as the APC Debugging Extension does on real pages.
    manifest->Remove("background");
    manifest->Set("devtools_page", "devtools.html");
    base::DictValue script;
    script.Set("matches", base::ListValue().Append("http://*/*"));
    script.Set("js", base::ListValue().Append("context.js"));
    manifest->Set("content_scripts",
                  base::ListValue().Append(std::move(script)));
    extension_dir.WriteFile(FILE_PATH_LITERAL("context.js"), "");
    extension_dir.WriteFile(FILE_PATH_LITERAL("devtools.html"),
                            "<!doctype html><script src='test.js'></script>");
  }
  extension_dir.WriteManifest(*manifest);
  SetCustomArg(custom_arg);
  ResultCatcher catcher;
  ASSERT_TRUE(LoadTestExtension(extension_dir.UnpackedPath(), *manifest));
#if !BUILDFLAG(IS_ANDROID)
  if (devtools) {
    // Keep a copy: navigation replaces the WebContents-owned committed URL.
    const GURL reload_url = contents->GetLastCommittedURL();
    ASSERT_TRUE(content::NavigateToURL(contents, reload_url));
    auto* window = DevToolsWindowTesting::OpenDevToolsWindowSync(
        contents, /*is_docked=*/false);
    ASSERT_TRUE(window);
    EXPECT_TRUE(catcher.GetNextResult()) << catcher.message();
    DevToolsWindowTesting::CloseDevToolsWindowSync(window);
    return;
  }
#else
  ASSERT_FALSE(devtools);
#endif  // !BUILDFLAG(IS_ANDROID)
  ASSERT_TRUE(catcher.GetNextResult()) << catcher.message();
}

IN_PROC_BROWSER_TEST_P(ApcPrivateApiTest, Snapshot) {
  RunTest(/*node_access=*/false);
}

IN_PROC_BROWSER_TEST_P(ApcPrivateApiTest, NodeBindings) {
  RunTest(/*node_access=*/true);
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(ApcPrivateApiTest, DevToolsNodeBindings) {
  RunTest(/*node_access=*/true, /*devtools=*/true);
}
#endif  // !BUILDFLAG(IS_ANDROID)

INSTANTIATE_TEST_SUITE_P(All,
                         ApcPrivateApiTest,
                         testing::ValuesIn(kAccessCases),
                         [](const testing::TestParamInfo<AccessCase>& info) {
                           return info.param.name;
                         });

}  // namespace
}  // namespace extensions
