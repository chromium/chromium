// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/unguessable_token.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/agents/permissions/chrome_permission_host_impl.h"
#include "chrome/browser/agents/permissions/chrome_permission_prompt_state.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/ui/webui/agent_permission_prompt/agent_permission_prompt_ui.h"
#include "chrome/common/agents/permissions/mojom/chrome_permission.mojom.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "components/surface_embed/browser/surface_embed_handle.h"
#include "components/surface_embed/browser/surface_embed_host.h"
#include "components/surface_embed/common/surface_embed.mojom.h"
#include "components/tabs/public/tab_interface.h"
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
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"
#include "url/origin.h"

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

  std::vector<mojo::Remote<mojom::ChromePermissionPrompt>> prompt_remotes;
  std::vector<mojo::PendingReceiver<mojom::ChromePermissionClient>>
      client_receivers;
  std::optional<base::UnguessableToken> first_id;
  for (size_t i = 0; i < ChromePermissionHostImpl::kMaxPromptsPerDocument;
       ++i) {
    mojo::Remote<mojom::ChromePermissionPrompt> prompt_remote;
    mojo::PendingRemote<mojom::ChromePermissionClient> client_remote;
    client_receivers.push_back(client_remote.InitWithNewPipeAndPassReceiver());
    base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
    remote->CreatePrompt(prompt_remote.BindNewPipeAndPassReceiver(),
                         std::move(client_remote), future.GetCallback());
    ASSERT_TRUE(future.Get().has_value());
    if (!first_id.has_value()) {
      first_id = future.Get();
    }
    prompt_remotes.push_back(std::move(prompt_remote));
  }

  // Opening a fresh pipe shares DocumentUserData state and enforces the cap.
  mojo::Remote<mojom::ChromePermissionHost> second_remote;
  ChromePermissionHostImpl::Create(main_rfh,
                                   second_remote.BindNewPipeAndPassReceiver());
  {
    mojo::Remote<mojom::ChromePermissionPrompt> prompt_remote;
    mojo::PendingRemote<mojom::ChromePermissionClient> client_remote;
    auto client_receiver = client_remote.InitWithNewPipeAndPassReceiver();
    base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
    second_remote->CreatePrompt(prompt_remote.BindNewPipeAndPassReceiver(),
                                std::move(client_remote), future.GetCallback());
    EXPECT_FALSE(future.Get().has_value());
  }

  // Disconnecting a prompt pipe destroys its WebContents and frees a slot.
  auto* host = ChromePermissionHostImpl::GetForCurrentDocument(main_rfh);
  ASSERT_TRUE(host);
  prompt_remotes.front().reset();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !host->HasPrompt(*first_id); }));
  {
    mojo::Remote<mojom::ChromePermissionPrompt> prompt_remote;
    mojo::PendingRemote<mojom::ChromePermissionClient> client_remote;
    auto client_receiver = client_remote.InitWithNewPipeAndPassReceiver();
    base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
    second_remote->CreatePrompt(prompt_remote.BindNewPipeAndPassReceiver(),
                                std::move(client_remote), future.GetCallback());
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

struct FakeChromePermissionClient : public mojom::ChromePermissionClient {
  // mojom::ChromePermissionClient:
  void OnPreferredSizeChanged(const gfx::Size& new_size) override {
    sizes.push_back(new_size);
  }

  void OnDecision(bool is_allowed) override { decisions.push_back(is_allowed); }

  std::vector<gfx::Size> sizes;
  std::vector<bool> decisions;
};

IN_PROC_BROWSER_TEST_F(ChromePermissionElementBrowserTest,
                       HostUpdatesPerPromptStateAndNotifiesClient) {
  extensions::TestExtensionDir dir;
  dir.WriteManifest(kManifestJson);
  dir.WriteFile(FILE_PATH_LITERAL("empty.html"),
                "<!doctype html><html></html>");
  const extensions::Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  content::WebContents* outer_contents = GetActiveWebContents();
  ASSERT_TRUE(
      NavigateToURL(outer_contents, extension->GetResourceURL("empty.html")));

  mojo::Remote<mojom::ChromePermissionHost> host_remote;
  ChromePermissionHostImpl::Create(outer_contents->GetPrimaryMainFrame(),
                                   host_remote.BindNewPipeAndPassReceiver());

  FakeChromePermissionClient client;
  mojo::Receiver<mojom::ChromePermissionClient> client_receiver(&client);
  mojo::Remote<mojom::ChromePermissionPrompt> prompt_remote;

  base::test::TestFuture<const std::optional<base::UnguessableToken>&>
      create_future;
  host_remote->CreatePrompt(prompt_remote.BindNewPipeAndPassReceiver(),
                            client_receiver.BindNewPipeAndPassRemote(),
                            create_future.GetCallback());
  const std::optional<base::UnguessableToken>& content_id = create_future.Get();
  ASSERT_TRUE(content_id.has_value());

  auto request = mojom::ChromePermissionRequest::New();
  request->read_tab_ids = {-1, 0, 7, 7, 9};
  request->actuate_tab_ids = {0, 9};
  request->origins.push_back(url::Origin::Create(GURL("https://example.com")));
  request->origins.push_back(url::Origin::Create(GURL("chrome://settings")));
  request->origins.emplace_back();
  prompt_remote->UpdateRequest(std::move(request));
  prompt_remote.FlushForTesting();

  auto* host = ChromePermissionHostImpl::GetForCurrentDocument(
      outer_contents->GetPrimaryMainFrame());
  ASSERT_TRUE(host);
  ChromePermissionPromptState* state = nullptr;
  for (content::WebContents* wc : host->GetPromptWebContentsForTesting()) {
    auto* candidate = ChromePermissionPromptState::FromWebContents(wc);
    if (candidate && candidate->content_id() == *content_id) {
      state = candidate;
      break;
    }
  }
  ASSERT_TRUE(state);
  ASSERT_TRUE(state->current_request());
  EXPECT_EQ(state->request_id(), 1u);
  EXPECT_EQ(state->requester_label(), "Agent Permission Element Test");
  EXPECT_EQ(state->current_request()->read_tab_ids, std::vector<int32_t>{7});
  EXPECT_EQ(state->current_request()->actuate_tab_ids, std::vector<int32_t>{9});
  EXPECT_EQ(state->current_request()->origins,
            std::vector<url::Origin>{
                url::Origin::Create(GURL("https://example.com"))});

  state->SetPreferredOverlaySize(gfx::Size(320, 240));
  state->RecordDecision(/*allowed=*/true);
  EXPECT_EQ(state->last_decision(),
            ChromePermissionPromptState::Decision::kAllowed);
  // Second decision for the same request is ignored (single-shot).
  state->RecordDecision(/*allowed=*/false);
  EXPECT_EQ(state->last_decision(),
            ChromePermissionPromptState::Decision::kAllowed);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return std::ranges::contains(client.sizes, gfx::Size(320, 240)) &&
           !client.decisions.empty();
  }));
  client_receiver.FlushForTesting();
  EXPECT_EQ(client.decisions, std::vector<bool>{true});
}

IN_PROC_BROWSER_TEST_F(ChromePermissionElementBrowserTest,
                       SetConfigUpdatesPromptState) {
  extensions::TestExtensionDir dir;
  const extensions::Extension* extension = LoadPermissionTestExtension(dir);
  ASSERT_TRUE(extension);

  content::WebContents* outer_contents = GetActiveWebContents();
  ASSERT_TRUE(
      NavigateToURL(outer_contents, extension->GetResourceURL("page.html")));

  content::WebContents* prompt_contents =
      WaitForSingleAttachedPrompt(outer_contents);
  ASSERT_TRUE(prompt_contents);
  auto* state = ChromePermissionPromptState::FromWebContents(prompt_contents);
  ASSERT_TRUE(state);

  ASSERT_TRUE(content::ExecJs(outer_contents, R"JS(
    document.getElementById('perm').setConfig({
      readTabs: [11],
      actuateTabs: [22, 33],
      origins: ['https://example.com/*', 'https://chromium.org'],
    });
  )JS"));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return state->current_request() &&
           state->current_request()->read_tab_ids == std::vector<int32_t>{11};
  }));
  ASSERT_TRUE(state->current_request());
  EXPECT_EQ(state->requester_label(), "Agent Permission Element Test");
  EXPECT_EQ(state->current_request()->actuate_tab_ids,
            (std::vector<int32_t>{22, 33}));
  EXPECT_EQ(state->current_request()->origins,
            (std::vector<url::Origin>{
                url::Origin::Create(GURL("https://example.com")),
                url::Origin::Create(GURL("https://chromium.org")),
            }));

  // Declarative attributes and invalid-input filtering work as well.
  ASSERT_TRUE(content::ExecJs(outer_contents, R"JS(
    const el = document.getElementById('perm');
    el.setAttribute('read-tabs', '0 -2 41 abc 42');
    el.setAttribute('actuate-tabs', '42 0');
    el.setAttribute('origins',
        'chrome://settings not-a-url https://good.test');
  )JS"));
  const std::vector<url::Origin> expected_origins = {
      url::Origin::Create(GURL("https://good.test")),
  };
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return state->current_request() &&
           state->current_request()->read_tab_ids == std::vector<int32_t>{41} &&
           state->current_request()->actuate_tab_ids ==
               std::vector<int32_t>{42} &&
           state->current_request()->origins == expected_origins;
  }));
}

IN_PROC_BROWSER_TEST_F(ChromePermissionElementBrowserTest,
                       MultipleConcurrentElementsAreIsolated) {
  extensions::TestExtensionDir dir;
  const extensions::Extension* extension = LoadPermissionTestExtension(dir);
  ASSERT_TRUE(extension);

  content::WebContents* outer_contents = GetActiveWebContents();
  ASSERT_TRUE(
      NavigateToURL(outer_contents, extension->GetResourceURL("page.html")));
  ASSERT_TRUE(WaitForSingleAttachedPrompt(outer_contents));

  ASSERT_TRUE(content::ExecJs(outer_contents, R"JS(
    window.__events = [];
    const el1 = document.getElementById('perm');
    el1.addEventListener('allow', () => window.__events.push('el1:allow'));
    el1.addEventListener('deny', () => window.__events.push('el1:deny'));
    el1.setConfig({readTabs: [101], actuateTabs: [], origins: []});

    const el2 = document.createElement('chrome-agent-permission');
    el2.id = 'perm2';
    el2.addEventListener('allow', () => window.__events.push('el2:allow'));
    el2.addEventListener('deny', () => window.__events.push('el2:deny'));
    el2.setConfig({readTabs: [], actuateTabs: [202], origins: []});
    document.body.appendChild(el2);
  )JS"));

  auto* host = ChromePermissionHostImpl::GetForCurrentDocument(
      outer_contents->GetPrimaryMainFrame());
  ASSERT_TRUE(host);

  ChromePermissionPromptState* state1 = nullptr;
  ChromePermissionPromptState* state2 = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    auto prompts = host->GetPromptWebContentsForTesting();
    if (prompts.size() != 2u) {
      return false;
    }
    state1 = nullptr;
    state2 = nullptr;
    for (content::WebContents* wc : prompts) {
      auto* s = ChromePermissionPromptState::FromWebContents(wc);
      if (!s || !s->current_request()) {
        return false;
      }
      if (s->current_request()->read_tab_ids == std::vector<int32_t>{101}) {
        state1 = s;
      } else if (s->current_request()->actuate_tab_ids ==
                 std::vector<int32_t>{202}) {
        state2 = s;
      }
    }
    return state1 != nullptr && state2 != nullptr;
  }));

  state1->SetPreferredOverlaySize(gfx::Size(320, 210));
  state2->SetPreferredOverlaySize(gfx::Size(320, 340));
  state1->RecordDecision(/*allowed=*/true);
  state2->RecordDecision(/*allowed=*/false);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(outer_contents,
                           "parseInt(document.getElementById('perm').style."
                           "height, 10) > 0 && "
                           "parseInt(document.getElementById('perm2').style."
                           "height, 10) > 0 && "
                           "window.__events.length === 2 && "
                           "window.__events.includes('el1:allow') && "
                           "window.__events.includes('el2:deny')")
        .ExtractBool();
  }));
}

IN_PROC_BROWSER_TEST_F(ChromePermissionElementBrowserTest,
                       AllowGrantsSelectedPermissionsInAgentService) {
  ASSERT_TRUE(embedded_test_server()->Start());
  content::WebContents* web_tab_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(web_tab_contents,
                            embedded_test_server()->GetURL("/empty.html")));
  const int web_tab_id =
      extensions::ExtensionTabUtil::GetTabId(web_tab_contents);
  tabs::TabInterface* web_tab =
      tabs::TabInterface::MaybeGetFromContents(web_tab_contents);
  ASSERT_TRUE(web_tab);
  const tabs::TabHandle web_tab_handle = web_tab->GetHandle();

  extensions::TestExtensionDir dir;
  const extensions::Extension* extension = LoadPermissionTestExtension(dir);
  ASSERT_TRUE(extension);

  auto* agent_service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(agent_service);
  Agent::Conversation conversation;
  conversation.id = "conv-1";
  conversation.title = u"Test Conversation";
  conversation.status = Agent::Conversation::Status::kOngoing;
  std::vector<Agent::Conversation> conversations;
  conversations.push_back(std::move(conversation));
  ASSERT_TRUE(agent_service->SetConversations(extension->id(),
                                              std::move(conversations)));

  Agent::Conversation::Task task;
  task.title = u"Test Task";
  ASSERT_TRUE(
      agent_service->StartTask(extension->id(), "conv-1", std::move(task)));

  // Open the extension page in a second tab so `web_tab_contents` stays open.
  ASSERT_TRUE(AddTabAtIndex(1, extension->GetResourceURL("page.html"),
                            ui::PAGE_TRANSITION_TYPED));
  content::WebContents* outer_contents = GetActiveWebContents();
  content::WebContents* prompt_contents =
      WaitForSingleAttachedPrompt(outer_contents);
  ASSERT_TRUE(prompt_contents);

  ASSERT_TRUE(content::ExecJs(outer_contents, content::JsReplace(
                                                  R"JS(
            window.__allowed = false;
            const el = document.getElementById('perm');
            el.addEventListener('allow', () => { window.__allowed = true; });
            el.setConfig({
              conversationId: 'conv-1',
              readTabs: [],
              actuateTabs: [$1],
              origins: ['https://example.com/*', 'https://denied.example/*'],
            });
          )JS",
                                                  web_tab_id)));

  // Wait for the prompt UI to render both origins, unselect denied.example,
  // and click Allow.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(prompt_contents,
                           "(() => {"
                           "  const sr = "
                           "document.querySelector('agent-permission-prompt-"
                           "app')?.shadowRoot;"
                           "  return Boolean(sr && "
                           "sr.querySelectorAll('.origin-chip').length === 2 "
                           "&& sr.querySelector('#allow-btn'));"
                           "})()")
        .ExtractBool();
  }));

  ASSERT_TRUE(content::ExecJs(prompt_contents, R"JS(
    const sr = document.querySelector('agent-permission-prompt-app').shadowRoot;
    for (const chip of sr.querySelectorAll('.origin-chip')) {
      if (chip.dataset.origin === 'https://denied.example') {
        chip.click();
      }
    }
    sr.querySelector('#allow-btn').click();
  )JS"));

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(outer_contents, "window.__allowed").ExtractBool();
  }));

  const Agent* agent = agent_service->GetAgent(extension->id());
  ASSERT_TRUE(agent);
  const Agent::Conversation* updated = nullptr;
  for (const auto& candidate : agent->conversations) {
    if (candidate.id == "conv-1") {
      updated = &candidate;
      break;
    }
  }
  ASSERT_TRUE(updated);
  ASSERT_TRUE(updated->active_task.has_value());
  const auto& perms = updated->active_task->permissions;
  EXPECT_TRUE(perms.allowed_write_tabs.contains(web_tab_handle));
  EXPECT_TRUE(perms.allowed_read_tabs.empty());
  EXPECT_TRUE(perms.allowed_origins.contains(
      url::Origin::Create(GURL("https://example.com"))));
  EXPECT_FALSE(perms.allowed_origins.contains(
      url::Origin::Create(GURL("https://denied.example"))));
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
