// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>

#include <memory>
#include <optional>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/unguessable_token.h"
#include "chrome/browser/agents/permissions/chrome_permission_host_impl.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/ui/webui/agent_permission_prompt/agent_permission_prompt_ui.h"
#include "chrome/common/agents/permissions/mojom/chrome_permission.mojom.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "components/surface_embed/browser/surface_embed_handle.h"
#include "components/surface_embed/browser/surface_embed_host.h"
#include "components/surface_embed/common/surface_embed.mojom.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/surface_embed_connector.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/test/test_extension_dir.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_associated_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace agents {
namespace {

constexpr char kManifestJson[] = R"JSON({
  "name": "Agent Permission Element Test",
  "version": "1.0",
  "manifest_version": 3,
  "agent": {}
})JSON";

constexpr char kExtensionPageHtml[] = R"HTML(<!doctype html>
<html>
<head><meta charset="utf-8"></head>
<body>
  <chrome-agent-permission id="perm"></chrome-agent-permission>
</body>
</html>
)HTML";

class ChromePermissionElementBrowserTest
    : public extensions::ExtensionBrowserTest {
 public:
  ChromePermissionElementBrowserTest() {
    feature_list_.InitWithFeatures(
        {features::kAgents, features::kAgentsPermissionElement,
         extensions_features::kApiAgent},
        {});
  }

 protected:
  const extensions::Extension* LoadPermissionTestExtension(
      extensions::TestExtensionDir& dir) {
    dir.WriteManifest(kManifestJson);
    dir.WriteFile(FILE_PATH_LITERAL("page.html"), kExtensionPageHtml);
    return LoadExtension(dir.UnpackedPath());
  }

  content::WebContents* WaitForSingleAttachedPrompt(
      content::WebContents* outer_contents) {
    content::WebContents* prompt = nullptr;
    EXPECT_TRUE(base::test::RunUntil([&]() {
      auto* host = ChromePermissionHostImpl::GetForCurrentDocument(
          outer_contents->GetPrimaryMainFrame());
      if (!host) {
        return false;
      }
      std::vector<content::WebContents*> prompts =
          host->GetPromptWebContentsForTesting();
      if (prompts.size() != 1u) {
        return false;
      }
      content::WebContents* candidate = prompts[0];
      if (!candidate->GetSurfaceEmbedConnector() ||
          candidate->GetLastCommittedURL() !=
              GURL(chrome::kChromeUIAgentPermissionPromptURL) ||
          candidate->IsLoading()) {
        return false;
      }
      prompt = candidate;
      return true;
    }));
    return prompt;
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class ChromePermissionElementDisabledBrowserTest
    : public extensions::ExtensionBrowserTest {
 public:
  ChromePermissionElementDisabledBrowserTest() {
    feature_list_.InitWithFeatures(
        {features::kAgents, extensions_features::kApiAgent},
        {features::kAgentsPermissionElement});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ChromePermissionElementBrowserTest,
                       ExtensionEmbedsSurfaceWebContents) {
  extensions::TestExtensionDir dir;
  const extensions::Extension* extension = LoadPermissionTestExtension(dir);
  ASSERT_TRUE(extension);

  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            extension->GetResourceURL("page.html")));

  content::WebContents* outer_contents = GetActiveWebContents();
  EXPECT_EQ(true,
            content::EvalJs(
                outer_contents,
                "Boolean(customElements.get('chrome-agent-permission'))"));
  EXPECT_EQ(true, content::EvalJs(
                      outer_contents,
                      "document.getElementById('perm').shadowRoot === null"));
  EXPECT_EQ(true,
            content::EvalJs(outer_contents,
                            "Object.getOwnPropertyNames("
                            "document.getElementById('perm')).length === 0"));

  content::WebContents* prompt_contents =
      WaitForSingleAttachedPrompt(outer_contents);
  ASSERT_TRUE(prompt_contents);
  EXPECT_FALSE(prompt_contents->GetPrimaryMainFrame()->IsErrorDocument());
  content::WebUI* web_ui = prompt_contents->GetWebUI();
  ASSERT_TRUE(web_ui);
  ASSERT_TRUE(web_ui->GetController());
  EXPECT_TRUE(web_ui->GetController()->GetAs<AgentPermissionPromptUI>());

  // Removing the element detaches and destroys the owned prompt WebContents.
  ASSERT_TRUE(content::ExecJs(outer_contents,
                              "document.getElementById('perm').remove();"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    auto* host = ChromePermissionHostImpl::GetForCurrentDocument(
        outer_contents->GetPrimaryMainFrame());
    return host && host->GetPromptWebContentsForTesting().empty();
  }));
}

IN_PROC_BROWSER_TEST_F(ChromePermissionElementBrowserTest,
                       PromptLimitIsEnforcedAcrossRebinds) {
  extensions::TestExtensionDir dir;
  dir.WriteManifest(kManifestJson);
  dir.WriteFile(FILE_PATH_LITERAL("empty.html"),
                "<!doctype html><html><body></body></html>");
  const extensions::Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            extension->GetResourceURL("empty.html")));

  content::RenderFrameHost* main_rfh =
      GetActiveWebContents()->GetPrimaryMainFrame();
  mojo::Remote<mojom::ChromePermissionHost> remote;
  ChromePermissionHostImpl::Create(main_rfh,
                                   remote.BindNewPipeAndPassReceiver());

  std::optional<base::UnguessableToken> first_id;
  for (size_t i = 0; i < ChromePermissionHostImpl::kMaxPromptsPerDocument;
       ++i) {
    base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
    remote->CreatePrompt(future.GetCallback());
    ASSERT_TRUE(future.Get().has_value());
    if (!first_id.has_value()) {
      first_id = future.Get();
    }
  }

  // Opening a fresh pipe shares DocumentUserData state and enforces the cap.
  mojo::Remote<mojom::ChromePermissionHost> second_remote;
  ChromePermissionHostImpl::Create(main_rfh,
                                   second_remote.BindNewPipeAndPassReceiver());
  {
    base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
    second_remote->CreatePrompt(future.GetCallback());
    EXPECT_FALSE(future.Get().has_value());
  }

  // Destroying a prompt frees a slot.
  second_remote->DestroyPrompt(*first_id);
  {
    base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
    second_remote->CreatePrompt(future.GetCallback());
    EXPECT_TRUE(future.Get().has_value());
  }
}

IN_PROC_BROWSER_TEST_F(ChromePermissionElementBrowserTest,
                       SurfaceEmbedHostRejectsBadMessagesAndForeignHandles) {
  extensions::TestExtensionDir dir;
  dir.WriteManifest(kManifestJson);
  dir.WriteFile(FILE_PATH_LITERAL("empty.html"),
                "<!doctype html><html><body></body></html>");
  const extensions::Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            extension->GetResourceURL("empty.html")));

  content::RenderFrameHost* main_rfh =
      GetActiveWebContents()->GetPrimaryMainFrame();
  auto filter = base::BindRepeating(
      [](content::RenderFrameHost* rfh,
         const base::UnguessableToken& content_id) {
        auto* prompt_host =
            ChromePermissionHostImpl::GetForCurrentDocument(rfh);
        return prompt_host && prompt_host->HasPrompt(content_id);
      },
      main_rfh);

  // Calling AttachConnector before SetSurfaceEmbed reports a bad message.
  {
    mojo::test::BadMessageObserver bad_message;
    mojo::AssociatedRemote<surface_embed::mojom::SurfaceEmbedHost> host;
    surface_embed::SurfaceEmbedHost::Create(
        main_rfh, host.BindNewEndpointAndPassDedicatedReceiver(), filter,
        /*validate_renderer_messages=*/true);
    host->AttachConnector(base::UnguessableToken::Create(),
                          /*is_embed_element_focused=*/false,
                          /*allow_pinch_zoom=*/false);
    EXPECT_EQ("AttachConnector called before SetSurfaceEmbed.",
              bad_message.WaitForBadMessage());
  }

  // Calling AttachConnector with a foreign SurfaceEmbedHandle (not created by
  // ChromePermissionHostImpl for this document) is ignored.
  std::unique_ptr<content::WebContents> foreign_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(main_rfh->GetBrowserContext()));
  surface_embed::SurfaceEmbedHandle::CreateForWebContents(
      foreign_contents.get());
  auto* foreign_handle = surface_embed::SurfaceEmbedHandle::FromWebContents(
      foreign_contents.get());

  mojo::AssociatedRemote<surface_embed::mojom::SurfaceEmbedHost> host;
  surface_embed::SurfaceEmbedHost::Create(
      main_rfh, host.BindNewEndpointAndPassDedicatedReceiver(), filter,
      /*validate_renderer_messages=*/true);
  mojo::PendingAssociatedRemote<surface_embed::mojom::SurfaceEmbed> dummy_embed;
  auto dummy_receiver = dummy_embed.InitWithNewEndpointAndPassReceiver();
  host->SetSurfaceEmbed(std::move(dummy_embed));
  host->AttachConnector(foreign_handle->id(),
                        /*is_embed_element_focused=*/false,
                        /*allow_pinch_zoom=*/false);
  host.FlushForTesting();
  EXPECT_EQ(nullptr, foreign_contents->GetSurfaceEmbedConnector());
}

IN_PROC_BROWSER_TEST_F(ChromePermissionElementBrowserTest,
                       SameProcessNavigationRebindsHost) {
  extensions::TestExtensionDir dir;
  dir.WriteManifest(kManifestJson);
  dir.WriteFile(FILE_PATH_LITERAL("page1.html"), kExtensionPageHtml);
  dir.WriteFile(FILE_PATH_LITERAL("page2.html"), kExtensionPageHtml);
  const extensions::Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  content::WebContents* outer_contents = GetActiveWebContents();
  ASSERT_TRUE(
      NavigateToURL(outer_contents, extension->GetResourceURL("page1.html")));
  const int initial_process_id =
      outer_contents->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID();
  ASSERT_TRUE(WaitForSingleAttachedPrompt(outer_contents));

  // Navigate same-process to another extension page and verify the renderer
  // rebinds ChromePermissionHost after WillReleaseScriptContext().
  ASSERT_TRUE(
      NavigateToURL(outer_contents, extension->GetResourceURL("page2.html")));
  EXPECT_EQ(
      initial_process_id,
      outer_contents->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID());
  ASSERT_TRUE(WaitForSingleAttachedPrompt(outer_contents));
}

IN_PROC_BROWSER_TEST_F(ChromePermissionElementBrowserTest,
                       NotDefinedInExtensionSubframe) {
  extensions::TestExtensionDir dir;
  dir.WriteManifest(kManifestJson);
  dir.WriteFile(FILE_PATH_LITERAL("subframe.html"), kExtensionPageHtml);
  dir.WriteFile(
      FILE_PATH_LITERAL("host.html"),
      "<!doctype html><html><body><iframe src='subframe.html'></iframe>"
      "</body></html>");
  const extensions::Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  content::WebContents* outer_contents = GetActiveWebContents();
  ASSERT_TRUE(
      NavigateToURL(outer_contents, extension->GetResourceURL("host.html")));
  content::RenderFrameHost* child_rfh =
      content::ChildFrameAt(outer_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(child_rfh);
  EXPECT_EQ(
      false,
      content::EvalJs(
          child_rfh, "Boolean(customElements.get('chrome-agent-permission'))"));
  EXPECT_EQ(nullptr, ChromePermissionHostImpl::GetForCurrentDocument(
                         outer_contents->GetPrimaryMainFrame()));
}

IN_PROC_BROWSER_TEST_F(ChromePermissionElementBrowserTest,
                       NotDefinedOnWebPages) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            embedded_test_server()->GetURL("/empty.html")));

  EXPECT_EQ(false,
            content::EvalJs(
                GetActiveWebContents(),
                "Boolean(customElements.get('chrome-agent-permission'))"));
  EXPECT_EQ(nullptr, ChromePermissionHostImpl::GetForCurrentDocument(
                         GetActiveWebContents()->GetPrimaryMainFrame()));
}

IN_PROC_BROWSER_TEST_F(ChromePermissionElementDisabledBrowserTest,
                       NotDefinedWhenFeatureDisabled) {
  extensions::TestExtensionDir dir;
  dir.WriteManifest(kManifestJson);
  dir.WriteFile(FILE_PATH_LITERAL("page.html"), kExtensionPageHtml);
  const extensions::Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            extension->GetResourceURL("page.html")));

  EXPECT_EQ(false,
            content::EvalJs(
                GetActiveWebContents(),
                "Boolean(customElements.get('chrome-agent-permission'))"));
  EXPECT_EQ(nullptr, ChromePermissionHostImpl::GetForCurrentDocument(
                         GetActiveWebContents()->GetPrimaryMainFrame()));
}

}  // namespace
}  // namespace agents
