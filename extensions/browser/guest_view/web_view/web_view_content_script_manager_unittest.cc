// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/guest_view/web_view/web_view_content_script_manager.h"

#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/web_contents_tester.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extensions_test.h"
#include "extensions/browser/guest_view/web_view/web_view_renderer_state.h"
#include "extensions/browser/mock_extension_system.h"
#include "extensions/browser/test_extensions_browser_client.h"
#include "extensions/browser/unloaded_extension_reason.h"
#include "extensions/browser/user_script_loader.h"
#include "extensions/browser/user_script_manager.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/mojom/host_id.mojom.h"
#include "extensions/common/mojom/match_origin_as_fallback.mojom-shared.h"
#include "extensions/common/url_pattern.h"
#include "extensions/common/user_script.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace extensions {
namespace {

using testing::UnorderedElementsAre;

class ExtensionSystemWithUserScriptManager : public MockExtensionSystem {
 public:
  using MockExtensionSystem::MockExtensionSystem;
  UserScriptManager* user_script_manager() override {
    if (!user_script_manager_) {
      user_script_manager_ =
          std::make_unique<UserScriptManager>(browser_context());
    }
    return user_script_manager_.get();
  }
  void Shutdown() override { user_script_manager_.reset(); }

 private:
  std::unique_ptr<UserScriptManager> user_script_manager_;
};

class WebViewContentScriptManagerTest : public ExtensionsTest {
 public:
  static constexpr int kViewInstanceId = 7;
  static constexpr int kGuestPid = 42;
  static constexpr int kGuestRid = 99;

  void SetUp() override {
    ExtensionsTest::SetUp();
    extensions_browser_client()->set_extension_system_factory(&system_factory_);
    static_cast<MockExtensionSystem*>(ExtensionSystem::Get(browser_context()))
        ->SetReady();
    extension_ = ExtensionBuilder("WebView Test Extension").Build();
    ASSERT_TRUE(extension_);
    ExtensionRegistry::Get(browser_context())->AddEnabled(extension_);
    embedder_wc_ = content::WebContentsTester::CreateTestWebContents(
        browser_context(), nullptr);

    WebViewRendererState::WebViewInfo info;
    info.embedder_process_id = embedder_rfh()->GetProcess()->GetID();
    info.instance_id = kViewInstanceId;
    info.owner_host = extension_->id();
    WebViewRendererState::GetInstance()->AddGuestForTesting(kGuestPid,
                                                            kGuestRid, info);
  }

  void TearDown() override {
    WebViewRendererState::GetInstance()->RemoveGuestForTesting(kGuestPid,
                                                               kGuestRid);
    embedder_wc_.reset();
    ExtensionsTest::TearDown();
  }

 protected:
  WebViewContentScriptManager* manager() {
    return WebViewContentScriptManager::Get(browser_context());
  }
  content::RenderFrameHost* embedder_rfh() {
    return embedder_wc_->GetPrimaryMainFrame();
  }
  int embedder_pid() { return embedder_rfh()->GetProcess()->GetDeprecatedID(); }
  mojom::HostID host_id() const {
    return mojom::HostID(mojom::HostID::HostType::kExtensions,
                         extension_->id());
  }

  std::unique_ptr<UserScript> MakeScript(const std::string& name,
                                         const std::string& match_pattern,
                                         const std::string& js_code = "",
                                         const std::string& css_code = "") {
    auto script = std::make_unique<UserScript>();
    script->set_id(UserScript::GenerateUserScriptID());
    script->set_name(name);
    script->set_host_id(host_id());
    script->set_consumer_instance_type(UserScript::WEBVIEW);
    URLPattern match(UserScript::ValidUserScriptSchemes(false));
    EXPECT_EQ(URLPattern::ParseResult::kSuccess, match.Parse(match_pattern));
    script->add_url_pattern(match);
    auto add_code = [&](UserScript::ContentList& list, const std::string& code,
                        const std::string& ext) {
      if (code.empty()) {
        return;
      }
      auto content = UserScript::Content::CreateInlineCode(
          extension_->GetResourceURL("inline_" + name + ext));
      content->set_content(code);
      list.push_back(std::move(content));
    };
    add_code(script->js_scripts(), js_code, ".js");
    add_code(script->css_scripts(), css_code, ".css");
    return script;
  }

  std::string AddScript(std::unique_ptr<UserScript> script) {
    std::string id = script->id();
    UserScriptList scripts;
    scripts.push_back(std::move(script));
    manager()->AddContentScripts(embedder_pid(), embedder_rfh(),
                                 kViewInstanceId, host_id(),
                                 std::move(scripts));
    return id;
  }

  void WaitForScriptsUpdated() {
    base::RunLoop loop;
    manager()->SignalOnScriptsUpdated(loop.QuitClosure());
    loop.Run();
  }

  std::set<std::string> GetRendererStateIds() {
    WebViewRendererState::WebViewInfo info;
    EXPECT_TRUE(WebViewRendererState::GetInstance()->GetInfo(kGuestPid,
                                                             kGuestRid, &info));
    return info.content_script_ids;
  }

  std::vector<const UserScript*> GetScripts(int view_id = kViewInstanceId) {
    return manager()->GetContentScripts(embedder_pid(), view_id);
  }

  void RemoveScripts(std::vector<std::string> names = {}) {
    manager()->RemoveContentScripts(embedder_pid(), kViewInstanceId, host_id(),
                                    names);
  }

  UserScriptLoader* loader() {
    return ExtensionSystem::Get(browser_context())
        ->user_script_manager()
        ->GetUserScriptLoaderByID(host_id());
  }

  scoped_refptr<const Extension> extension_;

 private:
  MockExtensionSystemFactory<ExtensionSystemWithUserScriptManager>
      system_factory_;
  std::unique_ptr<content::WebContents> embedder_wc_;
};

TEST_F(WebViewContentScriptManagerTest,
       AddAndGetContentScriptsRetainsMetadataWithoutBodies) {
  auto js = MakeScript("js_rule", "*://primary.example/*", "void 0;");
  js->set_match_all_frames(true);
  js->set_match_origin_as_fallback(
      mojom::MatchOriginAsFallbackBehavior::kMatchForAboutSchemeAndClimbTree);
  URLPattern exclude(UserScript::ValidUserScriptSchemes(false));
  ASSERT_EQ(URLPattern::ParseResult::kSuccess,
            exclude.Parse("*://excluded.example/*"));
  js->add_exclude_url_pattern(exclude);
  js->add_glob("https://primary.example/*");
  js->add_exclude_glob("https://excluded.example/*");
  const std::string js_id = AddScript(std::move(js));
  const std::string css_id =
      AddScript(MakeScript("css_rule", "<all_urls>", "", "body {}"));

  EXPECT_THAT(manager()->GetContentScriptIDSet(embedder_pid(), kViewInstanceId),
              UnorderedElementsAre(js_id, css_id));

  std::vector<const UserScript*> stored = GetScripts();
  ASSERT_EQ(2u, stored.size());
  const UserScript* stored_js =
      stored[0]->name() == "js_rule" ? stored[0] : stored[1];
  const UserScript* stored_css =
      stored[0]->name() == "css_rule" ? stored[0] : stored[1];

  EXPECT_EQ(js_id, stored_js->id());
  EXPECT_TRUE(stored_js->match_all_frames());
  EXPECT_EQ(
      mojom::MatchOriginAsFallbackBehavior::kMatchForAboutSchemeAndClimbTree,
      stored_js->match_origin_as_fallback());
  EXPECT_TRUE(stored_js->url_patterns().MatchesSecurityOrigin(
      GURL("https://primary.example/path")));
  EXPECT_TRUE(stored_js->exclude_url_patterns().MatchesSecurityOrigin(
      GURL("https://excluded.example/path")));
  EXPECT_THAT(stored_js->globs(),
              UnorderedElementsAre("https://primary.example/*"));
  EXPECT_THAT(stored_js->exclude_globs(),
              UnorderedElementsAre("https://excluded.example/*"));
  ASSERT_EQ(1u, stored_js->js_scripts().size());
  EXPECT_TRUE(stored_js->js_scripts()[0]->GetContent().empty());

  EXPECT_EQ(css_id, stored_css->id());
  EXPECT_TRUE(stored_css->js_scripts().empty());
  ASSERT_EQ(1u, stored_css->css_scripts().size());
  EXPECT_TRUE(stored_css->css_scripts()[0]->GetContent().empty());
  EXPECT_TRUE(GetScripts(kViewInstanceId + 1).empty());

  WaitForScriptsUpdated();
  EXPECT_TRUE(loader()->HasLoadedScripts());
}

TEST_F(WebViewContentScriptManagerTest,
       ReplaceByNameUpdatesMetadataAndRevokesOldId) {
  auto first = MakeScript("shared", "*://first.example/*", "void 0;");
  first->set_match_all_frames(true);
  const std::string first_id = AddScript(std::move(first));
  EXPECT_THAT(GetRendererStateIds(), UnorderedElementsAre(first_id));

  const std::string second_id =
      AddScript(MakeScript("shared", "*://second.example/*", "", "body{}"));
  EXPECT_THAT(GetRendererStateIds(), UnorderedElementsAre(second_id));
  std::vector<const UserScript*> stored = GetScripts();
  ASSERT_EQ(1u, stored.size());
  EXPECT_EQ(second_id, stored[0]->id());
  EXPECT_TRUE(stored[0]->js_scripts().empty());
  EXPECT_FALSE(stored[0]->match_all_frames());
  EXPECT_TRUE(stored[0]->url_patterns().MatchesSecurityOrigin(
      GURL("https://second.example/")));
  WaitForScriptsUpdated();
}

TEST_F(WebViewContentScriptManagerTest,
       RemoveNamedEmptyListAndAllContentScriptsCleansUpState) {
  AddScript(MakeScript("r1", "*://one.example/*", "void 0;"));
  const std::string id2 =
      AddScript(MakeScript("r2", "*://two.example/*", "void 0;"));

  // Selective removal, empty-list removal, then RemoveAll.
  RemoveScripts({"r1"});
  EXPECT_THAT(GetRendererStateIds(), UnorderedElementsAre(id2));

  RemoveScripts();
  EXPECT_TRUE(GetRendererStateIds().empty());

  AddScript(MakeScript("r3", "*://three.example/*", "void 0;"));
  manager()->RemoveAllContentScriptsForWebView(embedder_pid(), kViewInstanceId);
  EXPECT_TRUE(GetScripts().empty());
  EXPECT_TRUE(GetRendererStateIds().empty());
  WaitForScriptsUpdated();
  EXPECT_FALSE(loader()->HasLoadedScripts());

  // Post-unload cleanup does not crash when the extension's loader is gone.
  AddScript(MakeScript("r4", "*://four.example/*", "void 0;"));
  WaitForScriptsUpdated();
  ExtensionRegistry::Get(browser_context())->RemoveEnabled(extension_->id());
  ExtensionRegistry::Get(browser_context())
      ->TriggerOnUnloaded(extension_.get(), UnloadedExtensionReason::DISABLE);
  manager()->RemoveAllContentScriptsForWebView(embedder_pid(), kViewInstanceId);
  EXPECT_TRUE(GetScripts().empty());
  EXPECT_TRUE(GetRendererStateIds().empty());
}

}  // namespace
}  // namespace extensions
