// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/run_until.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/api/glic_private/glic_extension_tab_picker_browsertest_base.h"
#include "chrome/browser/extensions/api/glic_private/glic_private_tab_sharing_event_router.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/public/service/glic_web_document_session.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/page_context_eligibility_helper.h"
#include "chrome/common/extensions/extension_constants.h"
#include "chrome/common/webui_url_constants.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "extensions/browser/background_script_executor.h"
#include "extensions/browser/extension_api_frame_id_map.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace extensions {
namespace {

class GlicExtensionTabPickerWebModeBrowserTest
    : public GlicExtensionTabPickerBaseFixture {
 public:
  GlicExtensionTabPickerWebModeBrowserTest()
      : GlicExtensionTabPickerBaseFixture("web") {}
};

class GlicExtensionTabPickerWebModeBfCacheBrowserTest
    : public GlicExtensionTabPickerBaseFixture {
 public:
  GlicExtensionTabPickerWebModeBfCacheBrowserTest()
      : GlicExtensionTabPickerBaseFixture("web", /*enable_bfcache=*/true) {}
};

// Verifies `kWeb` (`tab_picker_mode = "web"`) enforces strict single-mode
// boundaries: reports `tabPickerMode: "web"`, disables `UnboundedElement` and
// subframe APIs in `tab_picker.html`, rejects `openPinnedTabPicker`, and leaves
// `getEmbedderDocumentId` unhandled on `onMessageExternal`.
IN_PROC_BROWSER_TEST_F(GlicExtensionTabPickerWebModeBrowserTest,
                       WebModeBlocksUnboundedSubframeAndModalPicker) {
  tabs::TabInterface* tab_a = GetActiveTab();
  ASSERT_TRUE(tab_a);
  ASSERT_TRUE(NavigateToURL(tab_a->GetContents(), AlphaUrl()));

  tabs::TabInterface* gemini_tab = OpenNewTab(GeminiHostUrl());
  ASSERT_TRUE(gemini_tab);
  SetupGeminiHostTab(gemini_tab->GetContents(), "conv-web-mode");

  EXPECT_THAT(
      SendExternalMessage(gemini_tab->GetContents(), "glicPrivate.getState")
          .ExtractString(),
      testing::HasSubstr("\"tabPickerMode\":\"web\""));

  // Native modal picker is disabled in `"web"` mode (single-mode enforcement).
  EXPECT_THAT(
      SendExternalMessage(gemini_tab->GetContents(),
                          "glicPrivate.tabSharing.openPinnedTabPicker", "{}")
          .ExtractString(),
      testing::HasSubstr("local-tab-picker-modal-disabled"));

  // `tab_picker.html` iframe does NOT get `UnboundedElement` or subframe APIs.
  const GURL picker_url(
      base::StringPrintf("chrome-extension://%s/tab_picker.html?cs=1",
                         extension_misc::kGlicExtensionId));
  ASSERT_TRUE(content::ExecJs(
      gemini_tab->GetContents(),
      content::JsReplace("window.mountPickerIframe('picker-web-blocked', $1);",
                         picker_url.spec())));
  content::RenderFrameHost* picker_rfh =
      FindPickerSubframe(gemini_tab->GetContents(), "cs=1");
  ASSERT_NE(picker_rfh, nullptr);
  const std::string doc_id =
      ExtensionApiFrameIdMap::GetDocumentId(
          gemini_tab->GetContents()->GetPrimaryMainFrame())
          .ToString();
  const std::string tab_a_id =
      MintOpaqueTabIdForNegativeTest(gemini_tab->GetContents(), tab_a);
  content::EvalJsResult iframe_blocked =
      content::EvalJs(picker_rfh, content::JsReplace(R"(
        (async () => {
          const capture = async (fn) => {
            try {
              await fn();
              return 'unexpected_ok';
            } catch (e) {
              return String(e);
            }
          };
          return {
            unboundedInstalled: 'showUnboundedElement' in HTMLElement.prototype,
            embedderErr: await capture(
                () => chrome.glicPrivate.getEmbedderDocumentId()),
            candidatesErr: await capture(
                () => chrome.glicPrivate.getPinCandidates($1)),
            pinErr: await capture(
                () => chrome.glicPrivate.pinTabs($1, [$2])),
          };
        })()
      )",
                                                     doc_id, tab_a_id));
  ASSERT_TRUE(iframe_blocked.is_ok()) << iframe_blocked.ExtractError();
  const base::DictValue& blocked_dict = iframe_blocked.ExtractDict();
  EXPECT_EQ(blocked_dict.FindBool("unboundedInstalled"),
            std::optional<bool>(false));
  EXPECT_THAT(blocked_dict.FindStr("embedderErr"),
              testing::Optional(
                  testing::HasSubstr("local-tab-picker-iframe-disabled")));
  EXPECT_THAT(
      blocked_dict.FindStr("candidatesErr"),
      testing::Optional(testing::HasSubstr("local-service-worker-required")));
  EXPECT_THAT(
      blocked_dict.FindStr("pinErr"),
      testing::Optional(testing::HasSubstr("local-service-worker-required")));
  ASSERT_TRUE(content::ExecJs(gemini_tab->GetContents(),
                              "window.unmountPickerIframe();"));

  // `getEmbedderDocumentId` is never exposed over `onMessageExternal`.
  EXPECT_THAT(
      SendExternalMessage(gemini_tab->GetContents(),
                          "glicPrivate.tabSharing.getEmbedderDocumentId", "{}")
          .ExtractString(),
      testing::HasSubstr("Unhandled message"));
}

// Verifies empty-query `getPinCandidates` clamps to 5 MRU-ordered tabs across
// windows, clamps `maxCandidates` lower bounds to 1, omits `domain`/`url`, and
// returns empty `title` for untitled tabs without leaking the host.
IN_PROC_BROWSER_TEST_F(GlicExtensionTabPickerWebModeBrowserTest,
                       EmptyQueryCapsMruOrderAndDomainStripping) {
  std::vector<tabs::TabInterface*> project_tabs;
  tabs::TabInterface* first_tab = GetActiveTab();
  ASSERT_TRUE(first_tab);
  ASSERT_TRUE(NavigateToURL(first_tab->GetContents(),
                            MakeTitledUrl("example.com", "Project 01")));
  project_tabs.push_back(first_tab);
  for (int i = 2; i <= 6; ++i) {
    tabs::TabInterface* tab = OpenNewTab(
        MakeTitledUrl("example.com", base::StringPrintf("Project %02d", i)));
    ASSERT_TRUE(tab);
    project_tabs.push_back(tab);
  }
  tabs::TabInterface* alpha_tab = OpenNewTab(AlphaUrl());
  tabs::TabInterface* untitled_tab =
      OpenNewTab(GURL("https://beta.example.com/untitled.html"));
  ASSERT_TRUE(alpha_tab && untitled_tab);

#if !BUILDFLAG(IS_ANDROID)
  BrowserWindowInterface* browser2 = CreateBrowser(profile());
  ASSERT_TRUE(browser2);
  TabListInterface* window2_tabs = TabListInterface::From(browser2);
  ASSERT_TRUE(window2_tabs);
  tabs::TabInterface* win2_tab = window2_tabs->GetActiveTab();
  ASSERT_TRUE(win2_tab);
  ASSERT_TRUE(NavigateToURL(win2_tab->GetContents(), GammaUrl()));
#else
  tabs::TabInterface* win2_tab = OpenNewTab(GammaUrl());
  ASSERT_TRUE(win2_tab);
#endif

  tabs::TabInterface* gemini_tab = OpenNewTab(GeminiHostUrl());
  ASSERT_TRUE(gemini_tab);
  SetupGeminiHostTab(gemini_tab->GetContents(), "conv-web-empty-cap");

  GlicPrivateTabSharingEventRouter* event_router =
      GlicPrivateTabSharingEventRouter::Get(profile());
  ASSERT_TRUE(event_router);
  event_router->SetWebPickerRateLimitForTesting(100.0, base::Milliseconds(1));

  base::Time prev_active_time;
  auto activate_in_order = [&](tabs::TabInterface* tab) {
    TabListInterface* tl =
        TabListInterface::From(tab->GetBrowserWindowInterface());
    ASSERT_TRUE(tl);
    const base::Time before = base::Time::Now();
    ASSERT_TRUE(base::test::RunUntil(
        [before]() { return base::Time::Now() > before; }));
    tl->ActivateTab(tab->GetHandle());
    tab->GetContents()->WasShown();
    const base::Time active_time = tab->GetLastActiveTime();
    ASSERT_GT(active_time, prev_active_time);
    prev_active_time = active_time;
  };
  for (tabs::TabInterface* tab : {project_tabs[0], project_tabs[4], win2_tab,
                                  alpha_tab, untitled_tab, gemini_tab}) {
    ASSERT_NO_FATAL_FAILURE(activate_in_order(tab));
  }

  ASSERT_TRUE(base::test::RunUntil([&]() {
    base::DictValue dict = ParseJsonDict(
        SendExternalMessage(gemini_tab->GetContents(),
                            "glicPrivate.tabSharing.getPinCandidates",
                            R"({"query":"Alpha Spec"})")
            .ExtractString());
    const base::ListValue* tabs = dict.FindList("tabs");
    if (!tabs || tabs->empty()) {
      return false;
    }
    const std::optional<std::string_view> id =
        (*tabs)[0].GetDict().FindStr("tabId");
    const std::optional<std::string_view> title =
        (*tabs)[0].GetDict().FindStr("title");
    const std::optional<std::string_view> fav =
        (*tabs)[0].GetDict().FindStr("faviconDataUrl");
    return id && title && *title == "Alpha Spec" && fav &&
           base::StartsWith(*fav, "data:image/png;base64,");
  }));
  const std::optional<std::string> alpha_id =
      GetExistingOpaqueTabId(gemini_tab->GetContents(), alpha_tab);
  ASSERT_TRUE(alpha_id.has_value());
  EXPECT_NE(*alpha_id,
            base::NumberToString(alpha_tab->GetHandle().raw_value()));

  for (const char* empty_args :
       {R"({"query":"","maxCandidates":100})", R"({"query":"   "})",
        R"({"maxCandidates":9007199254740991})", "undefined", "null"}) {
    SCOPED_TRACE(empty_args);
    const std::string raw_json =
        SendExternalMessage(gemini_tab->GetContents(),
                            "glicPrivate.tabSharing.getPinCandidates",
                            empty_args)
            .ExtractString();
    EXPECT_THAT(raw_json, testing::Not(testing::HasSubstr("example.com")));
    EXPECT_THAT(raw_json, testing::Not(testing::HasSubstr("\"domain\"")));
    EXPECT_THAT(raw_json, testing::Not(testing::HasSubstr("\"url\"")));

    base::DictValue dict = ParseJsonDict(raw_json);
    const base::ListValue* tabs = dict.FindList("tabs");
    ASSERT_TRUE(tabs);
    ASSERT_EQ(tabs->size(), 5u);

    std::vector<std::string> returned_ids;
    for (const base::Value& entry : *tabs) {
      ASSERT_TRUE(entry.is_dict());
      const base::DictValue& t = entry.GetDict();
      EXPECT_EQ(t.Find("domain"), nullptr);
      EXPECT_EQ(t.Find("url"), nullptr);
      ASSERT_TRUE(t.FindStr("tabId").has_value());
      ASSERT_TRUE(t.FindStr("title").has_value());
      ASSERT_TRUE(t.FindBool("isPinned").has_value());
      returned_ids.emplace_back(*t.FindStr("tabId"));
    }

    EXPECT_EQ(returned_ids[0],
              GetExistingOpaqueTabId(gemini_tab->GetContents(), untitled_tab));
    EXPECT_NE(returned_ids[0],
              base::NumberToString(untitled_tab->GetHandle().raw_value()));
    EXPECT_EQ((*tabs)[0].GetDict().FindStr("title"), "");
    EXPECT_EQ((*tabs)[0].GetDict().Find("faviconDataUrl"), nullptr);
    EXPECT_EQ(returned_ids[1], *alpha_id);
    EXPECT_EQ((*tabs)[1].GetDict().FindStr("title"), "Alpha Spec");
    EXPECT_THAT(
        (*tabs)[1].GetDict().FindStr("faviconDataUrl"),
        testing::Optional(testing::StartsWith("data:image/png;base64,")));
    EXPECT_EQ(returned_ids[2],
              GetExistingOpaqueTabId(gemini_tab->GetContents(), win2_tab));
    EXPECT_EQ(returned_ids[3], GetExistingOpaqueTabId(gemini_tab->GetContents(),
                                                      project_tabs[4]));
    EXPECT_EQ(returned_ids[4], GetExistingOpaqueTabId(gemini_tab->GetContents(),
                                                      project_tabs[0]));
  }

  for (const char* clamped_one_args :
       {R"({"maxCandidates":0})", R"({"maxCandidates":-5})",
        R"({"maxCandidates":0.5})", R"({"maxCandidates":1})"}) {
    SCOPED_TRACE(clamped_one_args);
    base::DictValue dict = ParseJsonDict(
        SendExternalMessage(gemini_tab->GetContents(),
                            "glicPrivate.tabSharing.getPinCandidates",
                            clamped_one_args)
            .ExtractString());
    const base::ListValue* tabs = dict.FindList("tabs");
    ASSERT_TRUE(tabs);
    EXPECT_EQ(tabs->size(), 1u);
  }
}

// Verifies non-empty `kWeb` search delegates directly to
// `GlicPinCandidateProvider::GetPinCandidates()` with `exclude_non_matches`
// enabled and a unified hard cap of 5: title ranking tiers (prefix > word
// prefix > substring, accent-insensitive), domain/URL matching with response
// domain stripping, and returning empty results for non-matching /
// punctuation-only queries.
IN_PROC_BROWSER_TEST_F(GlicExtensionTabPickerWebModeBrowserTest,
                       SearchCapRankingAccentInsensitivityAndDomainMatching) {
  tabs::TabInterface* first_tab = GetActiveTab();
  ASSERT_TRUE(first_tab);
  ASSERT_TRUE(NavigateToURL(first_tab->GetContents(),
                            MakeTitledUrl("example.com", "Project 01")));
  for (int i = 2; i <= 12; ++i) {
    ASSERT_TRUE(OpenNewTab(
        MakeTitledUrl("example.com", base::StringPrintf("Project %02d", i))));
  }
  tabs::TabInterface* alpha_prefix_tab = OpenNewTab(AlphaUrl());
  tabs::TabInterface* alpha_word_tab =
      OpenNewTab(MakeTitledUrl("beta.example.com", "My Alpha Notes"));
  tabs::TabInterface* alpha_substr_tab =
      OpenNewTab(MakeTitledUrl("gamma.example.com", "Prealpha Guide"));
  tabs::TabInterface* unicode_tab =
      OpenNewTab(GURL("https://beta.example.com/unicode.html"));
  tabs::TabInterface* untitled_tab =
      OpenNewTab(GURL("https://beta.example.com/untitled.html"));
  ASSERT_TRUE(alpha_prefix_tab && alpha_word_tab && alpha_substr_tab &&
              unicode_tab && untitled_tab);

  tabs::TabInterface* gemini_tab = OpenNewTab(GeminiHostUrl());
  ASSERT_TRUE(gemini_tab);
  SetupGeminiHostTab(gemini_tab->GetContents(), "conv-web-search");

  GlicPrivateTabSharingEventRouter* event_router =
      GlicPrivateTabSharingEventRouter::Get(profile());
  ASSERT_TRUE(event_router);
  event_router->SetWebPickerRateLimitForTesting(100.0, base::Milliseconds(1));

  // Non-empty query matching 12 tabs clamps strictly to 5.
  for (const char* search_cap_args :
       {R"({"query":"Project","maxCandidates":999})",
        R"({"query":"Project","maxCandidates":9007199254740991})"}) {
    SCOPED_TRACE(search_cap_args);
    const std::string raw_json =
        SendExternalMessage(gemini_tab->GetContents(),
                            "glicPrivate.tabSharing.getPinCandidates",
                            search_cap_args)
            .ExtractString();
    EXPECT_THAT(raw_json, testing::Not(testing::HasSubstr("example.com")));
    EXPECT_THAT(raw_json, testing::Not(testing::HasSubstr("\"domain\"")));
    base::DictValue dict = ParseJsonDict(raw_json);
    const base::ListValue* tabs = dict.FindList("tabs");
    ASSERT_TRUE(tabs);
    EXPECT_EQ(tabs->size(), 5u);
  }

  // Ranking order: title prefix > title word prefix > title substring.
  {
    const std::string raw_json =
        SendExternalMessage(gemini_tab->GetContents(),
                            "glicPrivate.tabSharing.getPinCandidates",
                            R"({"query":"alpha"})")
            .ExtractString();
    EXPECT_THAT(raw_json,
                testing::Not(testing::HasSubstr("alpha.example.com")));
    EXPECT_THAT(raw_json, testing::Not(testing::HasSubstr("\"domain\"")));
    base::DictValue dict = ParseJsonDict(raw_json);
    const base::ListValue* tabs = dict.FindList("tabs");
    ASSERT_TRUE(tabs);
    ASSERT_EQ(tabs->size(), 3u);
    EXPECT_EQ(
        (*tabs)[0].GetDict().FindStr("tabId"),
        GetExistingOpaqueTabId(gemini_tab->GetContents(), alpha_prefix_tab));
    EXPECT_EQ(
        (*tabs)[1].GetDict().FindStr("tabId"),
        GetExistingOpaqueTabId(gemini_tab->GetContents(), alpha_word_tab));
    EXPECT_EQ(
        (*tabs)[2].GetDict().FindStr("tabId"),
        GetExistingOpaqueTabId(gemini_tab->GetContents(), alpha_substr_tab));
  }

  // Accent-insensitive matching (`"ubersicht"` -> `"Übersicht Report"`).
  {
    base::DictValue accent_dict = ParseJsonDict(
        SendExternalMessage(gemini_tab->GetContents(),
                            "glicPrivate.tabSharing.getPinCandidates",
                            R"({"query":"ubersicht"})")
            .ExtractString());
    const base::ListValue* accent_tabs = accent_dict.FindList("tabs");
    ASSERT_TRUE(accent_tabs);
    ASSERT_EQ(accent_tabs->size(), 1u);
    EXPECT_EQ((*accent_tabs)[0].GetDict().FindStr("tabId"),
              GetExistingOpaqueTabId(gemini_tab->GetContents(), unicode_tab));
  }
  EXPECT_EQ(GetExistingOpaqueTabId(gemini_tab->GetContents(), first_tab),
            std::nullopt);

  // Domain query delegates to `GlicPinCandidateProvider::GetPinCandidates()`
  // (returning only the 3 `beta.example.com` tabs) while stripping
  // `"domain"`/`"url"` from the response.
  {
    const std::string raw_json =
        SendExternalMessage(
            gemini_tab->GetContents(),
            "glicPrivate.tabSharing.getPinCandidates",
            R"({"query":"beta.example.com","maxCandidates":10})")
            .ExtractString();
    EXPECT_THAT(raw_json, testing::Not(testing::HasSubstr("beta.example.com")));
    EXPECT_THAT(raw_json, testing::Not(testing::HasSubstr("\"domain\"")));
    EXPECT_THAT(raw_json, testing::Not(testing::HasSubstr("\"url\"")));
    base::DictValue domain_dict = ParseJsonDict(raw_json);
    const base::ListValue* domain_tabs = domain_dict.FindList("tabs");
    ASSERT_TRUE(domain_tabs);
    ASSERT_EQ(domain_tabs->size(), 3u);
    std::vector<std::optional<std::string>> matching_ids;
    for (size_t i = 0; i < 3; ++i) {
      ASSERT_TRUE((*domain_tabs)[i].GetDict().FindStr("tabId").has_value());
      matching_ids.emplace_back(*(*domain_tabs)[i].GetDict().FindStr("tabId"));
    }
    EXPECT_THAT(
        matching_ids,
        testing::UnorderedElementsAre(
            GetExistingOpaqueTabId(gemini_tab->GetContents(), alpha_word_tab),
            GetExistingOpaqueTabId(gemini_tab->GetContents(), unicode_tab),
            GetExistingOpaqueTabId(gemini_tab->GetContents(), untitled_tab)));
  }

  // Non-matching, punctuation-only, and ICU-ignorable queries omit all
  // non-matching tabs and return an empty list.
  for (const char* edge_args : {
           R"({"query":"zzzzzz","maxCandidates":10})",
           R"({"query":"!!!","maxCandidates":10})",
           R"({"query":"---","maxCandidates":10})",
           R"({"query":"\u200b","maxCandidates":10})",
       }) {
    SCOPED_TRACE(edge_args);
    base::DictValue edge_dict =
        ParseJsonDict(SendExternalMessage(
                          gemini_tab->GetContents(),
                          "glicPrivate.tabSharing.getPinCandidates", edge_args)
                          .ExtractString());
    const base::ListValue* edge_tabs = edge_dict.FindList("tabs");
    ASSERT_TRUE(edge_tabs);
    EXPECT_TRUE(edge_tabs->empty());
  }
}

// Verifies `kWeb` `getPinCandidates` requires transient user activation when
// starting/re-arming a picker session or changing the search query, allows
// passive same-query refreshes while `web_picker_active`, and enforces the
// per-session pull rate limit.
IN_PROC_BROWSER_TEST_F(GlicExtensionTabPickerWebModeBrowserTest,
                       GetPinCandidatesGestureEnforcementAndRateLimit) {
  tabs::TabInterface* tab_a = GetActiveTab();
  ASSERT_TRUE(tab_a);
  ASSERT_TRUE(NavigateToURL(tab_a->GetContents(), AlphaUrl()));

  tabs::TabInterface* gemini_tab = OpenNewTab(GeminiHostUrl());
  ASSERT_TRUE(gemini_tab);
  SetupGeminiHostTab(gemini_tab->GetContents(), "conv-web-gesture-rate");

  // Clear the transient activation granted by `EvalJs` in `SetupGeminiHostTab`
  // so step 1 runs with a genuinely gesture-free host frame.
  static_cast<void>(gemini_tab->GetContents()
                        ->GetPrimaryMainFrame()
                        ->ConsumeTransientUserActivation());
  ASSERT_FALSE(gemini_tab->GetContents()
                   ->GetPrimaryMainFrame()
                   ->HasTransientUserActivation());

  const std::string doc_id =
      ExtensionApiFrameIdMap::GetDocumentId(
          gemini_tab->GetContents()->GetPrimaryMainFrame())
          .ToString();
  GlicPrivateTabSharingEventRouter* event_router =
      GlicPrivateTabSharingEventRouter::Get(profile());
  ASSERT_TRUE(event_router);

  // 1. Initial `getPinCandidates` without user activation is rejected and does
  //    NOT activate observers or surface handles.
  EXPECT_THAT(SendExternalMessage(gemini_tab->GetContents(),
                                  "glicPrivate.tabSharing.getPinCandidates",
                                  "{}", content::EXECUTE_SCRIPT_NO_USER_GESTURE)
                  .ExtractString(),
              testing::HasSubstr("local-missing-user-gesture"));
  EXPECT_FALSE(event_router->IsWebPickerActiveForTesting(doc_id));
  EXPECT_FALSE(event_router->HasCandidateObserverForTesting());
  EXPECT_FALSE(
      event_router->IsWebCandidateSurfaced(doc_id, tab_a->GetHandle()));
  EXPECT_EQ(GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_a),
            std::nullopt);

  // 2. Initial `getPinCandidates` WITH user activation succeeds and arms
  //    `web_picker_active`.
  const std::string candidates_json =
      SendExternalMessage(gemini_tab->GetContents(),
                          "glicPrivate.tabSharing.getPinCandidates", "{}")
          .ExtractString();
  const std::optional<std::string> tab_a_opaque_id =
      GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_a);
  ASSERT_TRUE(tab_a_opaque_id.has_value());
  const std::string tab_a_id = *tab_a_opaque_id;
  EXPECT_THAT(candidates_json, testing::HasSubstr(tab_a_id));
  EXPECT_TRUE(event_router->IsWebPickerActiveForTesting(doc_id));
  EXPECT_TRUE(event_router->HasCandidateObserverForTesting());

  // 3. Consume transient activation via `pinTabs` so the host frame has NO
  //    active user gesture, then verify:
  //    - a passive same-query refresh (`{}`) succeeds without a gesture while
  //      `web_picker_active` is true;
  //    - changing the search query (`{"query":"Alpha"}`) without a gesture is
  //      rejected;
  //    - changing the search query WITH a gesture succeeds.
  EXPECT_THAT(SendExternalMessage(
                  gemini_tab->GetContents(), "glicPrivate.tabSharing.pinTabs",
                  base::StringPrintf(R"({"tabIds":["%s"]})", tab_a_id.c_str()))
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));
  EXPECT_FALSE(gemini_tab->GetContents()
                   ->GetPrimaryMainFrame()
                   ->HasTransientUserActivation());

  EXPECT_THAT(SendExternalMessage(gemini_tab->GetContents(),
                                  "glicPrivate.tabSharing.getPinCandidates",
                                  "{}", content::EXECUTE_SCRIPT_NO_USER_GESTURE)
                  .ExtractString(),
              testing::HasSubstr("\"tabs\""));
  EXPECT_THAT(SendExternalMessage(gemini_tab->GetContents(),
                                  "glicPrivate.tabSharing.getPinCandidates",
                                  R"({"query":"Alpha"})",
                                  content::EXECUTE_SCRIPT_NO_USER_GESTURE)
                  .ExtractString(),
              testing::HasSubstr("local-missing-user-gesture"));
  EXPECT_THAT(SendExternalMessage(gemini_tab->GetContents(),
                                  "glicPrivate.tabSharing.getPinCandidates",
                                  R"({"query":"Alpha"})")
                  .ExtractString(),
              testing::HasSubstr("\"tabs\""));

  // 4. Per-session pull rate limit rejects bursts exceeding the token bucket,
  //    and `switchConversation` must NOT reset the bucket.
  event_router->SetWebPickerRateLimitForTesting(3.0, base::Seconds(60));
  for (int i = 0; i < 3; ++i) {
    EXPECT_THAT(SendExternalMessage(gemini_tab->GetContents(),
                                    "glicPrivate.tabSharing.getPinCandidates",
                                    R"({"query":"Alpha"})")
                    .ExtractString(),
                testing::HasSubstr("\"tabs\""));
  }
  EXPECT_THAT(SendExternalMessage(gemini_tab->GetContents(),
                                  "glicPrivate.tabSharing.getPinCandidates",
                                  R"({"query":"Alpha"})")
                  .ExtractString(),
              testing::HasSubstr("local-rate-limited"));

  EXPECT_THAT(SendExternalMessage(
                  gemini_tab->GetContents(), "glicPrivate.switchConversation",
                  R"({"conversationId":"conv-web-gesture-rate-2"})")
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));
  EXPECT_THAT(
      SendExternalMessage(gemini_tab->GetContents(),
                          "glicPrivate.tabSharing.getPinCandidates", "{}")
          .ExtractString(),
      testing::HasSubstr("local-rate-limited"));
}

// Verifies `kWeb` `pinTabs` surfaced-candidate gating, non-vacuous
// same-document eligibility rejection (both `pushState` denylist path and
// dynamically embedded ineligible subframe flipping `PageContextEligibility`
// while still surfaced), cross-document TOCTOU, single-use transient user
// activation consumption, `maxSelectableTabs`, live port push, and
// secondary-account / Incognito / non-Gemini origin rejections.
IN_PROC_BROWSER_TEST_F(
    GlicExtensionTabPickerWebModeBrowserTest,
    PinTabsEligibilitySameDocumentToctouAndSingleUseGesture) {
  tabs::TabInterface* unsurfaced_tab = GetActiveTab();
  ASSERT_TRUE(unsurfaced_tab);
  ASSERT_TRUE(NavigateToURL(unsurfaced_tab->GetContents(),
                            MakeTitledUrl("example.com", "Hidden Old Tab")));
  tabs::TabInterface* extra_1 =
      OpenNewTab(MakeTitledUrl("example.com", "Extra 1"));
  tabs::TabInterface* extra_2 =
      OpenNewTab(MakeTitledUrl("example.com", "Extra 2"));
  tabs::TabInterface* tab_a = OpenNewTab(AlphaUrl());
  tabs::TabInterface* tab_b = OpenNewTab(BetaUrl());
  tabs::TabInterface* tab_c = OpenNewTab(GammaUrl());
  tabs::TabInterface* ntp_tab = OpenNewTab(GURL(chrome::kChromeUINewTabURL));
  tabs::TabInterface* pce_ineligible_tab =
      OpenNewTab(GURL("https://ineligible.example.com/test_doc"));
  tabs::TabInterface* denylist_tab =
      OpenNewTab(GURL("https://blocked-denylist.example.com/test_doc"));
  tabs::TabInterface* denylist_path_tab =
      OpenNewTab(GURL("https://example.com/forbidden-context/test_doc"));
  ASSERT_TRUE(extra_1 && extra_2 && tab_a && tab_b && tab_c && ntp_tab &&
              pce_ineligible_tab && denylist_tab && denylist_path_tab);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    auto* helper = tabs::PageContextEligibilityHelper::From(pce_ineligible_tab);
    return helper &&
           helper->IsPageContextEligible() ==
               optimization_guide::PageContextEligibilityStatus::kNotEligible;
  }));

  for (tabs::TabInterface* tab :
       {extra_1, extra_2, tab_a, tab_b, tab_c, ntp_tab, pce_ineligible_tab,
        denylist_tab, denylist_path_tab}) {
    const base::Time before = base::Time::Now();
    ASSERT_TRUE(base::test::RunUntil(
        [before]() { return base::Time::Now() > before; }));
    ActivateTabHandle(tab->GetHandle());
    tab->GetContents()->WasShown();
  }

  tabs::TabInterface* gemini_tab = OpenNewTab(GeminiHostUrl());
  ASSERT_TRUE(gemini_tab);
  SetupGeminiHostTab(gemini_tab->GetContents(), "conv-web-pin");

  glic::GlicWebDocumentSession* session =
      glic::GlicWebDocumentSession::GetForCurrentDocument(
          gemini_tab->GetContents()->GetPrimaryMainFrame());
  ASSERT_TRUE(session && session->sharing_manager());
  static_cast<glic::GlicSharingManagerInternal*>(session->sharing_manager())
      ->SetMaxPinnedTabs(2);

  const std::string doc_id =
      ExtensionApiFrameIdMap::GetDocumentId(
          gemini_tab->GetContents()->GetPrimaryMainFrame())
          .ToString();

  GlicPrivateTabSharingEventRouter* event_router =
      GlicPrivateTabSharingEventRouter::Get(profile());
  ASSERT_TRUE(event_router);

  // Before `getPinCandidates`, raw decimal handles and unmapped/unsurfaced
  // opaque tokens are rejected.
  const std::string tab_a_raw_id =
      base::NumberToString(tab_a->GetHandle().raw_value());
  EXPECT_THAT(
      SendExternalMessage(
          gemini_tab->GetContents(), "glicPrivate.tabSharing.pinTabs",
          base::StringPrintf(R"({"tabIds":["%s"]})", tab_a_raw_id.c_str()))
          .ExtractString(),
      testing::HasSubstr("\"ok\":false"));
  EXPECT_THAT(SendExternalMessage(
                  gemini_tab->GetContents(), "glicPrivate.tabSharing.pinTabs",
                  base::StringPrintf(
                      R"({"tabIds":["%s"]})",
                      base::UnguessableToken::Create().ToString().c_str()))
                  .ExtractString(),
              testing::HasSubstr("\"ok\":false"));
  EXPECT_TRUE(session->sharing_manager()->GetPinnedTabs().empty());

  // Surface top-5 eligible tabs; ineligible tabs are filtered out and do not
  // receive opaque tab IDs even though they were activated more recently.
  std::string tab_a_id;
  std::string tab_b_id;
  std::string tab_c_id;
  {
    base::DictValue dict = ParseJsonDict(
        SendExternalMessage(gemini_tab->GetContents(),
                            "glicPrivate.tabSharing.getPinCandidates", "{}")
            .ExtractString());
    EXPECT_EQ(dict.FindInt("maxSelectableTabs"), 2);
    const base::ListValue* tabs = dict.FindList("tabs");
    ASSERT_TRUE(tabs);
    std::vector<std::string> ids;
    for (const base::Value& entry : *tabs) {
      ASSERT_TRUE(entry.GetDict().FindStr("tabId").has_value());
      ids.emplace_back(*entry.GetDict().FindStr("tabId"));
    }
    EXPECT_EQ(ids.size(), 5u);
    std::optional<std::string> maybe_a =
        GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_a);
    std::optional<std::string> maybe_b =
        GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_b);
    std::optional<std::string> maybe_c =
        GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_c);
    ASSERT_TRUE(maybe_a.has_value() && maybe_b.has_value() &&
                maybe_c.has_value());
    tab_a_id = *maybe_a;
    tab_b_id = *maybe_b;
    tab_c_id = *maybe_c;
    EXPECT_NE(tab_a_id, tab_a_raw_id);
    EXPECT_THAT(ids, testing::Contains(tab_a_id));
    EXPECT_THAT(ids, testing::Contains(tab_b_id));
    EXPECT_THAT(ids, testing::Contains(tab_c_id));
    EXPECT_EQ(GetExistingOpaqueTabId(gemini_tab->GetContents(), unsurfaced_tab),
              std::nullopt);
    EXPECT_EQ(GetExistingOpaqueTabId(gemini_tab->GetContents(), ntp_tab),
              std::nullopt);
    EXPECT_EQ(
        GetExistingOpaqueTabId(gemini_tab->GetContents(), pce_ineligible_tab),
        std::nullopt);
    EXPECT_EQ(GetExistingOpaqueTabId(gemini_tab->GetContents(), denylist_tab),
              std::nullopt);
    EXPECT_EQ(
        GetExistingOpaqueTabId(gemini_tab->GetContents(), denylist_path_tab),
        std::nullopt);
  }

  // Raw decimal handle is still rejected even after `tab_a` is surfaced.
  EXPECT_THAT(
      SendExternalMessage(
          gemini_tab->GetContents(), "glicPrivate.tabSharing.pinTabs",
          base::StringPrintf(R"({"tabIds":["%s"]})", tab_a_raw_id.c_str()))
          .ExtractString(),
      testing::HasSubstr("\"ok\":false"));

  // Unsurfaced eligible tab is rejected even if an opaque token exists.
  const std::string unsurfaced_id =
      MintOpaqueTabIdForNegativeTest(gemini_tab->GetContents(), unsurfaced_tab);
  EXPECT_THAT(
      SendExternalMessage(
          gemini_tab->GetContents(), "glicPrivate.tabSharing.pinTabs",
          base::StringPrintf(R"({"tabIds":["%s"]})", unsurfaced_id.c_str()))
          .ExtractString(),
      testing::HasSubstr("\"ok\":false"));

  // Non-vacuous same-document eligibility check #1: `extra_1` is still
  // surfaced on the SAME document (`IsWebCandidateSurfaced == true`), then
  // same-document `history.pushState` moves its URL onto the denylisted path
  // `/forbidden-context/...` -> `IsEligibleTabPickerCandidate` rejects it!
  const std::optional<std::string> extra_1_opaque =
      GetExistingOpaqueTabId(gemini_tab->GetContents(), extra_1);
  ASSERT_TRUE(extra_1_opaque.has_value());
  const std::string extra_1_id = *extra_1_opaque;
  ASSERT_TRUE(
      event_router->IsWebCandidateSurfaced(doc_id, extra_1->GetHandle()));
  ASSERT_TRUE(content::ExecJs(
      extra_1->GetContents(),
      "history.pushState(null, '', '/forbidden-context/same-doc');"));
  EXPECT_TRUE(
      event_router->IsWebCandidateSurfaced(doc_id, extra_1->GetHandle()));
  EXPECT_THAT(
      SendExternalMessage(
          gemini_tab->GetContents(), "glicPrivate.tabSharing.pinTabs",
          base::StringPrintf(R"({"tabIds":["%s"]})", extra_1_id.c_str()))
          .ExtractString(),
      testing::HasSubstr("\"ok\":false"));
  EXPECT_TRUE(session->sharing_manager()->GetPinnedTabs().empty());

  // Non-vacuous same-document eligibility check #2: `extra_2` is still
  // surfaced on the SAME document (`IsWebCandidateSurfaced == true`), then
  // embedding an `ineligible.example.com` subframe triggers
  // `PageContextEligibilityObserver::DidFinishNavigation` on the same primary
  // document, flipping `PageContextEligibilityHelper` to `kNotEligible` ->
  // `IsEligibleTabPickerCandidate` rejects it!
  const std::optional<std::string> extra_2_opaque =
      GetExistingOpaqueTabId(gemini_tab->GetContents(), extra_2);
  ASSERT_TRUE(extra_2_opaque.has_value());
  const std::string extra_2_id = *extra_2_opaque;
  ASSERT_TRUE(
      event_router->IsWebCandidateSurfaced(doc_id, extra_2->GetHandle()));
  ASSERT_TRUE(content::ExecJs(extra_2->GetContents(), R"(
      (() => {
        const f = document.createElement('iframe');
        f.src = 'https://ineligible.example.com/test_doc';
        document.body.appendChild(f);
      })()
    )"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    auto* helper = tabs::PageContextEligibilityHelper::From(extra_2);
    return helper &&
           helper->IsPageContextEligible() ==
               optimization_guide::PageContextEligibilityStatus::kNotEligible;
  }));
  EXPECT_TRUE(
      event_router->IsWebCandidateSurfaced(doc_id, extra_2->GetHandle()));
  EXPECT_THAT(
      SendExternalMessage(
          gemini_tab->GetContents(), "glicPrivate.tabSharing.pinTabs",
          base::StringPrintf(R"({"tabIds":["%s"]})", extra_2_id.c_str()))
          .ExtractString(),
      testing::HasSubstr("\"ok\":false"));
  EXPECT_TRUE(session->sharing_manager()->GetPinnedTabs().empty());

  // Single-use transient user activation: first `pinTabs` with user activation
  // succeeds and consumes the activation; a second `pinTabs` without a fresh
  // gesture is immediately rejected.
  EXPECT_THAT(SendExternalMessage(
                  gemini_tab->GetContents(), "glicPrivate.tabSharing.pinTabs",
                  base::StringPrintf(R"({"tabIds":["%s"]})", tab_a_id.c_str()))
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));
  EXPECT_FALSE(gemini_tab->GetContents()
                   ->GetPrimaryMainFrame()
                   ->HasTransientUserActivation());
  EXPECT_THAT(SendExternalMessage(
                  gemini_tab->GetContents(), "glicPrivate.tabSharing.pinTabs",
                  base::StringPrintf(R"({"tabIds":["%s"]})", tab_b_id.c_str()),
                  content::EXECUTE_SCRIPT_NO_USER_GESTURE)
                  .ExtractString(),
              testing::HasSubstr("local-missing-user-gesture"));
  EXPECT_EQ(session->sharing_manager()->GetPinnedTabs().size(), 1u);

  // Pin second tab with a fresh gesture -> succeeds and notifies port.
  EXPECT_THAT(SendExternalMessage(
                  gemini_tab->GetContents(), "glicPrivate.tabSharing.pinTabs",
                  base::StringPrintf(R"({"tabIds":["%s"]})", tab_b_id.c_str()))
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(
               gemini_tab->GetContents(),
               content::JsReplace("window.__pinnedTabIds.length === 2 && "
                                  "window.__pinnedTabIds.includes($1) && "
                                  "window.__pinnedTabIds.includes($2)",
                                  tab_a_id, tab_b_id)) == true;
  }));

  // 3rd tab exceeds `maxSelectableTabs` (2) -> returns `ok: false`.
  EXPECT_THAT(SendExternalMessage(
                  gemini_tab->GetContents(), "glicPrivate.tabSharing.pinTabs",
                  base::StringPrintf(R"({"tabIds":["%s"]})", tab_c_id.c_str()))
                  .ExtractString(),
              testing::HasSubstr("\"ok\":false"));
  EXPECT_EQ(session->sharing_manager()->GetPinnedTabs().size(), 2u);

  // Already-pinned tabs are excluded from `getPinCandidates`.
  {
    base::DictValue dict = ParseJsonDict(
        SendExternalMessage(gemini_tab->GetContents(),
                            "glicPrivate.tabSharing.getPinCandidates",
                            R"({"query":"Alpha"})")
            .ExtractString());
    const base::ListValue* tabs = dict.FindList("tabs");
    ASSERT_TRUE(tabs);
    for (const base::Value& entry : *tabs) {
      EXPECT_NE(entry.GetDict().FindStr("tabId"), tab_a_id);
      EXPECT_NE(entry.GetDict().FindStr("tabId"), tab_b_id);
    }
  }

  // Cross-document navigation TOCTOU invalidates `tab_c`'s surfaced handle.
  ASSERT_TRUE(event_router->IsWebCandidateSurfaced(doc_id, tab_c->GetHandle()));
  EXPECT_THAT(SendExternalMessage(
                  gemini_tab->GetContents(), "glicPrivate.tabSharing.unpinTabs",
                  base::StringPrintf(R"({"tabIds":["%s"]})", tab_b_id.c_str()))
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));
  ASSERT_TRUE(NavigateToURL(tab_c->GetContents(),
                            MakeTitledUrl("beta.example.com", "New Bank")));
  EXPECT_FALSE(
      event_router->IsWebCandidateSurfaced(doc_id, tab_c->GetHandle()));
  EXPECT_THAT(SendExternalMessage(
                  gemini_tab->GetContents(), "glicPrivate.tabSharing.pinTabs",
                  base::StringPrintf(R"({"tabIds":["%s"]})", tab_c_id.c_str()))
                  .ExtractString(),
              testing::HasSubstr("\"ok\":false"));

  // Conversation switch clears surfaced handles and rotates opaque tab IDs.
  EXPECT_THAT(SendExternalMessage(gemini_tab->GetContents(),
                                  "glicPrivate.switchConversation",
                                  R"({"conversationId":"conv-web-pin-2"})")
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));
  EXPECT_FALSE(
      event_router->IsWebCandidateSurfaced(doc_id, tab_a->GetHandle()));
  EXPECT_EQ(GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_a),
            std::nullopt);
  EXPECT_THAT(SendExternalMessage(
                  gemini_tab->GetContents(), "glicPrivate.tabSharing.pinTabs",
                  base::StringPrintf(R"({"tabIds":["%s"]})", tab_a_id.c_str()))
                  .ExtractString(),
              testing::HasSubstr("\"ok\":false"));

  // Re-surface and verify live port push when a new tab opens + background
  // rejection, and that `tab_a` received a fresh rotated opaque ID.
  const std::string resurfaced_json =
      SendExternalMessage(gemini_tab->GetContents(),
                          "glicPrivate.tabSharing.getPinCandidates", "{}")
          .ExtractString();
  const std::optional<std::string> rotated_tab_a_id =
      GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_a);
  ASSERT_TRUE(rotated_tab_a_id.has_value());
  EXPECT_NE(*rotated_tab_a_id, tab_a_id);
  EXPECT_THAT(resurfaced_json, testing::HasSubstr(*rotated_tab_a_id));
  tabs::TabInterface* tab_d =
      OpenNewTab(MakeTitledUrl("alpha.example.com", "Delta Initial"));
  ASSERT_TRUE(tab_d);
  EXPECT_THAT(
      SendExternalMessage(gemini_tab->GetContents(),
                          "glicPrivate.tabSharing.getPinCandidates", "{}")
          .ExtractString(),
      testing::HasSubstr("local-no-active-tab"));
  EXPECT_THAT(
      SendExternalMessage(
          gemini_tab->GetContents(), "glicPrivate.tabSharing.pinTabs",
          base::StringPrintf(R"({"tabIds":["%s"]})", rotated_tab_a_id->c_str()))
          .ExtractString(),
      testing::HasSubstr("local-no-active-tab"));

  // Re-activate `gemini_tab` and ensure it is visible before navigating
  // background `tab_d` so live `pinCandidatesChanged` delivery does not depend
  // on whether `TabModel` activation fires before `WasShown()` on Android.
  ActivateTabHandle(gemini_tab->GetHandle());
  gemini_tab->GetContents()->WasShown();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return gemini_tab->IsActivated() &&
           gemini_tab->GetContents()->GetVisibility() !=
               content::Visibility::HIDDEN;
  }));
  ASSERT_TRUE(content::ExecJs(gemini_tab->GetContents(),
                              "window.__portEvents.length = 0;"));
  ASSERT_TRUE(
      NavigateToURL(tab_d->GetContents(),
                    MakeTitledUrl("alpha.example.com", "Delta Live Tab")));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(gemini_tab->GetContents(),
                           "window.__portEvents.some((e) => e && e.type === "
                           "'pinCandidatesChanged')") == true;
  }));
  {
    base::DictValue dict = ParseJsonDict(
        SendExternalMessage(gemini_tab->GetContents(),
                            "glicPrivate.tabSharing.getPinCandidates",
                            R"({"query":"Delta Live"})")
            .ExtractString());
    const base::ListValue* tabs = dict.FindList("tabs");
    ASSERT_TRUE(tabs && !tabs->empty());
    EXPECT_EQ((*tabs)[0].GetDict().FindStr("tabId"),
              GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_d));
    EXPECT_EQ((*tabs)[0].GetDict().FindStr("title"), "Delta Live Tab");
  }

  // Secondary account, Incognito, and non-Gemini origins are rejected.
  tabs::TabInterface* secondary_acct_tab =
      OpenNewTab(GURL("https://gemini.google.com/u/1/gemini_picker_host.html"));
  ASSERT_TRUE(secondary_acct_tab);
  EXPECT_THAT(
      SendExternalMessage(secondary_acct_tab->GetContents(),
                          "glicPrivate.tabSharing.getPinCandidates", "{}")
          .ExtractString(),
      testing::HasSubstr("local-account-mismatch"));
  EXPECT_THAT(
      SendExternalMessage(
          secondary_acct_tab->GetContents(), "glicPrivate.tabSharing.pinTabs",
          base::StringPrintf(R"({"tabIds":["%s"]})", tab_a_id.c_str()))
          .ExtractString(),
      testing::HasSubstr("local-account-mismatch"));

#if !BUILDFLAG(IS_ANDROID)
  BrowserWindowInterface* incognito_browser =
      PlatformBrowserTest::CreateIncognitoBrowser();
  ASSERT_TRUE(incognito_browser);
  tabs::TabInterface* incognito_tab =
      TabListInterface::From(incognito_browser)->GetActiveTab();
  ASSERT_TRUE(incognito_tab);
  ASSERT_TRUE(NavigateToURL(incognito_tab->GetContents(), GeminiHostUrl()));
  EXPECT_THAT(
      SendExternalMessage(incognito_tab->GetContents(),
                          "glicPrivate.tabSharing.getPinCandidates", "{}")
          .ExtractString(),
      testing::HasSubstr("__error"));
#endif

  tabs::TabInterface* www_google_tab =
      OpenNewTab(GURL("https://www.google.com/gemini_picker_host.html"));
  ASSERT_TRUE(www_google_tab);
  EXPECT_THAT(
      SendExternalMessage(www_google_tab->GetContents(),
                          "glicPrivate.tabSharing.getPinCandidates", "{}")
          .ExtractString(),
      testing::HasSubstr("bad sender origin"));

  tabs::TabInterface* docs_tab =
      OpenNewTab(GURL("https://docs.google.com/gemini_picker_host.html"));
  ASSERT_TRUE(docs_tab);
  EXPECT_THAT(
      SendExternalMessage(docs_tab->GetContents(),
                          "glicPrivate.tabSharing.getPinCandidates", "{}")
          .ExtractString(),
      testing::HasSubstr("no_runtime"));
}

// Verifies 20-handle LRU eviction, 60s live-observer inactivity expiry that
// preserves `surfaced_web_candidate_handles` (so pausing >60s and clicking a
// visible row still pins), re-arming with a gesture after expiry, and
// cross-tab isolation when another tab closes its port (`OnListenerRemoved`).
IN_PROC_BROWSER_TEST_F(
    GlicExtensionTabPickerWebModeBrowserTest,
    InactivityExpiryPreservesSurfacedHandlesAndPortCloseIsolation) {
  tabs::TabInterface* first_tab = GetActiveTab();
  ASSERT_TRUE(first_tab);
  ASSERT_TRUE(NavigateToURL(first_tab->GetContents(),
                            MakeTitledUrl("example.com", "BucketA Item 01")));
  for (int i = 2; i <= 5; ++i) {
    ASSERT_TRUE(OpenNewTab(MakeTitledUrl(
        "example.com", base::StringPrintf("BucketA Item %02d", i))));
  }
  for (const char* bucket : {"BucketB", "BucketD", "BucketE"}) {
    for (int i = 1; i <= 5; ++i) {
      ASSERT_TRUE(OpenNewTab(MakeTitledUrl(
          "example.com", base::StringPrintf("%s Item %02d", bucket, i))));
    }
  }
  tabs::TabInterface* bucket_c_tab =
      OpenNewTab(MakeTitledUrl("example.com", "BucketC Extra 21"));
  ASSERT_TRUE(bucket_c_tab);

  tabs::TabInterface* gemini_tab = OpenNewTab(GeminiHostUrl());
  ASSERT_TRUE(gemini_tab);
  SetupGeminiHostTab(gemini_tab->GetContents(), "conv-web-lru");

  const std::string doc_id =
      ExtensionApiFrameIdMap::GetDocumentId(
          gemini_tab->GetContents()->GetPrimaryMainFrame())
          .ToString();
  GlicPrivateTabSharingEventRouter* event_router =
      GlicPrivateTabSharingEventRouter::Get(profile());
  ASSERT_TRUE(event_router);
  event_router->SetWebPickerRateLimitForTesting(100.0, base::Milliseconds(1));
  EXPECT_FALSE(event_router->HasCandidateObserverForTesting());
  EXPECT_FALSE(event_router->IsWebPickerActiveForTesting(doc_id));

  // Surface 5 BucketA, 5 BucketB, 5 BucketD, 5 BucketE, and 1 BucketC ->
  // lowest-ranked BucketA handle (`[4]`, inserted first in reverse order) is
  // evicted from the 20-handle LRU ring while top-ranked `[0]` survives.
  base::DictValue first_dict = ParseJsonDict(
      SendExternalMessage(gemini_tab->GetContents(),
                          "glicPrivate.tabSharing.getPinCandidates",
                          R"({"query":"BucketA"})")
          .ExtractString());
  const base::ListValue* bucket_a_tabs = first_dict.FindList("tabs");
  ASSERT_TRUE(bucket_a_tabs && bucket_a_tabs->size() == 5u);
  const std::string top_ranked_bucket_a_id(
      *(*bucket_a_tabs)[0].GetDict().FindStr("tabId"));
  const std::string lowest_ranked_bucket_a_id(
      *(*bucket_a_tabs)[4].GetDict().FindStr("tabId"));

  for (const char* bucket : {"BucketB", "BucketD", "BucketE"}) {
    EXPECT_THAT(
        SendExternalMessage(gemini_tab->GetContents(),
                            "glicPrivate.tabSharing.getPinCandidates",
                            base::StringPrintf(R"({"query":"%s"})", bucket))
            .ExtractString(),
        testing::HasSubstr(bucket));
  }
  EXPECT_THAT(SendExternalMessage(gemini_tab->GetContents(),
                                  "glicPrivate.tabSharing.getPinCandidates",
                                  R"({"query":"BucketC","maxCandidates":1})")
                  .ExtractString(),
              testing::HasSubstr("BucketC"));

  EXPECT_THAT(SendExternalMessage(
                  gemini_tab->GetContents(), "glicPrivate.tabSharing.pinTabs",
                  base::StringPrintf(R"({"tabIds":["%s"]})",
                                     lowest_ranked_bucket_a_id.c_str()))
                  .ExtractString(),
              testing::HasSubstr("\"ok\":false"));
  const std::optional<tabs::TabHandle> top_ranked_handle =
      event_router->ResolveOpaqueTabId(doc_id, top_ranked_bucket_a_id);
  ASSERT_TRUE(top_ranked_handle.has_value());
  EXPECT_TRUE(event_router->IsWebCandidateSurfaced(doc_id, *top_ranked_handle));

  // Passive repeat of the exact same query does NOT extend expiry; a changed
  // query DOES extend it.
  event_router->SetWebPickerInactivityTimeoutForTesting(base::Seconds(60));
  const std::optional<std::string> bucket_c_opaque =
      GetExistingOpaqueTabId(gemini_tab->GetContents(), bucket_c_tab);
  ASSERT_TRUE(bucket_c_opaque.has_value());
  const std::string bucket_c_id = *bucket_c_opaque;
  EXPECT_THAT(SendExternalMessage(gemini_tab->GetContents(),
                                  "glicPrivate.tabSharing.getPinCandidates",
                                  R"({"query":"BucketC Extra"})")
                  .ExtractString(),
              testing::HasSubstr(bucket_c_id));
  const std::optional<base::TimeTicks> expiry_after_first =
      event_router->GetWebPickerExpiryTimeForTesting(doc_id);
  ASSERT_TRUE(expiry_after_first.has_value());

  event_router->SetWebPickerInactivityTimeoutForTesting(base::Seconds(180));
  EXPECT_THAT(SendExternalMessage(gemini_tab->GetContents(),
                                  "glicPrivate.tabSharing.getPinCandidates",
                                  R"({"query":"BucketC Extra"})",
                                  content::EXECUTE_SCRIPT_NO_USER_GESTURE)
                  .ExtractString(),
              testing::HasSubstr(bucket_c_id));
  EXPECT_EQ(event_router->GetWebPickerExpiryTimeForTesting(doc_id),
            expiry_after_first);

  EXPECT_THAT(SendExternalMessage(gemini_tab->GetContents(),
                                  "glicPrivate.tabSharing.getPinCandidates",
                                  R"({"query":"BucketC"})")
                  .ExtractString(),
              testing::HasSubstr(bucket_c_id));
  const std::optional<base::TimeTicks> expiry_after_change =
      event_router->GetWebPickerExpiryTimeForTesting(doc_id);
  ASSERT_TRUE(expiry_after_change.has_value());
  EXPECT_GT(*expiry_after_change, *expiry_after_first);

  // Firing inactivity expiry stops live candidate observers while preserving
  // `surfaced_web_candidate_handles`, so pausing >60s and clicking a visible
  // row with a fresh user gesture still pins cleanly!
  event_router->FireWebPickerExpiryForTesting(doc_id);
  EXPECT_FALSE(event_router->IsWebPickerActiveForTesting(doc_id));
  EXPECT_FALSE(event_router->HasCandidateObserverForTesting());
  EXPECT_TRUE(
      event_router->IsWebCandidateSurfaced(doc_id, bucket_c_tab->GetHandle()));
  EXPECT_THAT(
      SendExternalMessage(
          gemini_tab->GetContents(), "glicPrivate.tabSharing.pinTabs",
          base::StringPrintf(R"({"tabIds":["%s"]})", bucket_c_id.c_str()))
          .ExtractString(),
      testing::HasSubstr("\"ok\":true"));

  // After expiry, a gesture-free `getPinCandidates` is rejected, while a
  // user-activated call re-arms live candidate observation.
  EXPECT_THAT(SendExternalMessage(gemini_tab->GetContents(),
                                  "glicPrivate.tabSharing.getPinCandidates",
                                  R"({"query":"BucketC"})",
                                  content::EXECUTE_SCRIPT_NO_USER_GESTURE)
                  .ExtractString(),
              testing::HasSubstr("local-missing-user-gesture"));
  EXPECT_THAT(SendExternalMessage(gemini_tab->GetContents(),
                                  "glicPrivate.tabSharing.getPinCandidates",
                                  R"({"query":"BucketB"})")
                  .ExtractString(),
              testing::HasSubstr("BucketB"));
  EXPECT_TRUE(event_router->IsWebPickerActiveForTesting(doc_id));
  EXPECT_TRUE(event_router->HasCandidateObserverForTesting());

  // Cross-tab `OnListenerRemoved` and opaque token isolation: open a second
  // Gemini tab B WITHOUT a port, surface `BucketA` in tab B, then close tab A's
  // port (removing the extension-wide `onPinCandidatesChanged` listener). Tab B
  // must get its own distinct opaque token for the same tab handle, reject
  // tab A's token and raw decimal handles, and keep its surfaced handles intact
  // after tab A disconnects!
  tabs::TabInterface* gemini_tab_b = OpenNewTab(GeminiHostUrl());
  ASSERT_TRUE(gemini_tab_b);
  const std::string doc_id_b =
      ExtensionApiFrameIdMap::GetDocumentId(
          gemini_tab_b->GetContents()->GetPrimaryMainFrame())
          .ToString();
  base::DictValue tab_b_candidates = ParseJsonDict(
      SendExternalMessage(gemini_tab_b->GetContents(),
                          "glicPrivate.tabSharing.getPinCandidates",
                          R"({"query":"BucketA"})")
          .ExtractString());
  const base::ListValue* tab_b_bucket_a = tab_b_candidates.FindList("tabs");
  ASSERT_TRUE(tab_b_bucket_a && !tab_b_bucket_a->empty());
  const std::optional<std::string> top_ranked_bucket_a_id_b =
      event_router->GetOpaqueTabIdForTesting(doc_id_b, *top_ranked_handle);
  ASSERT_TRUE(top_ranked_bucket_a_id_b.has_value());
  EXPECT_NE(*top_ranked_bucket_a_id_b, top_ranked_bucket_a_id);
  EXPECT_EQ((*tab_b_bucket_a)[0].GetDict().FindStr("tabId"),
            *top_ranked_bucket_a_id_b);
  EXPECT_TRUE(
      event_router->IsWebCandidateSurfaced(doc_id_b, *top_ranked_handle));

  ASSERT_TRUE(content::ExecJs(gemini_tab->GetContents(),
                              "window.__tabSharingPort.disconnect();"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !event_router->IsWebPickerActiveForTesting(doc_id) &&
           !event_router->HasCandidateObserverForTesting();
  }));
  EXPECT_TRUE(
      event_router->IsWebCandidateSurfaced(doc_id_b, *top_ranked_handle));
  // Tab B rejects tab A's opaque token and raw decimal handle.
  EXPECT_THAT(SendExternalMessage(
                  gemini_tab_b->GetContents(), "glicPrivate.tabSharing.pinTabs",
                  base::StringPrintf(R"({"tabIds":["%s"]})",
                                     top_ranked_bucket_a_id.c_str()))
                  .ExtractString(),
              testing::HasSubstr("\"ok\":false"));
  EXPECT_THAT(
      SendExternalMessage(
          gemini_tab_b->GetContents(), "glicPrivate.tabSharing.pinTabs",
          base::StringPrintf(
              R"({"tabIds":["%s"]})",
              base::NumberToString(top_ranked_handle->raw_value()).c_str()))
          .ExtractString(),
      testing::HasSubstr("\"ok\":false"));
  EXPECT_THAT(SendExternalMessage(
                  gemini_tab_b->GetContents(), "glicPrivate.tabSharing.pinTabs",
                  base::StringPrintf(R"({"tabIds":["%s"]})",
                                     top_ranked_bucket_a_id_b->c_str()))
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));
}

// Verifies cold-SW error propagation, multi-port disconnect, `resetState`, and
// multi-tab `switchConversation` cleanup in `kWeb` mode.
IN_PROC_BROWSER_TEST_F(GlicExtensionTabPickerWebModeBrowserTest,
                       WebModeColdSwErrorsPortLifecycleAndMultiTabSwitch) {
  tabs::TabInterface* tab_a = GetActiveTab();
  ASSERT_TRUE(tab_a);
  ASSERT_TRUE(NavigateToURL(tab_a->GetContents(), AlphaUrl()));

  // 1. Cold-SW secondary account (`/u/1/`) returns `local-account-mismatch`
  //    rather than swallowing `getState` errors into `Unhandled message`.
  tabs::TabInterface* secondary_tab =
      OpenNewTab(GURL("https://gemini.google.com/u/1/gemini_picker_host.html"));
  ASSERT_TRUE(secondary_tab);
  EXPECT_THAT(
      SendExternalMessage(secondary_tab->GetContents(),
                          "glicPrivate.tabSharing.getPinCandidates", "{}")
          .ExtractString(),
      testing::HasSubstr("local-account-mismatch"));
  EXPECT_THAT(
      SendExternalMessage(
          secondary_tab->GetContents(), "glicPrivate.tabSharing.pinTabs",
          base::StringPrintf(
              R"({"tabIds":["%s"]})",
              base::UnguessableToken::Create().ToString().c_str()))
          .ExtractString(),
      testing::HasSubstr("local-account-mismatch"));

  // 2. Fresh Gemini tab without a connected port: user-activated
  //    `getPinCandidates` surfaces `tab_a` without spinning up observers.
  tabs::TabInterface* gemini_tab = OpenNewTab(GeminiHostUrl());
  ASSERT_TRUE(gemini_tab);
  const std::string doc_id =
      ExtensionApiFrameIdMap::GetDocumentId(
          gemini_tab->GetContents()->GetPrimaryMainFrame())
          .ToString();
  GlicPrivateTabSharingEventRouter* event_router =
      GlicPrivateTabSharingEventRouter::Get(profile());
  ASSERT_TRUE(event_router);

  const std::string initial_candidates_json =
      SendExternalMessage(gemini_tab->GetContents(),
                          "glicPrivate.tabSharing.getPinCandidates", "{}")
          .ExtractString();
  const std::optional<std::string> tab_a_opaque =
      GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_a);
  ASSERT_TRUE(tab_a_opaque.has_value());
  const std::string tab_a_id = *tab_a_opaque;
  EXPECT_THAT(initial_candidates_json, testing::HasSubstr(tab_a_id));
  EXPECT_TRUE(event_router->IsWebCandidateSurfaced(doc_id, tab_a->GetHandle()));
  EXPECT_FALSE(event_router->IsWebPickerActiveForTesting(doc_id));
  EXPECT_FALSE(event_router->HasCandidateObserverForTesting());

  // 3. Connect two ports, background `gemini_tab`, and verify a rejected
  //    background `getPinCandidates` does NOT activate observers.
  ASSERT_TRUE(
      content::ExecJs(gemini_tab->GetContents(),
                      content::JsReplace(R"(
        const opts = {name: 'glicPrivate.tabSharing'};
        window.__p1 = chrome.runtime.connect($1, opts);
        window.__p2 = chrome.runtime.connect($1, opts);
      )",
                                         extension_misc::kGlicExtensionId)));
  ActivateTabHandle(tab_a->GetHandle());
  EXPECT_THAT(
      SendExternalMessage(gemini_tab->GetContents(),
                          "glicPrivate.tabSharing.getPinCandidates", "{}")
          .ExtractString(),
      testing::HasSubstr("local-no-active-tab"));
  EXPECT_FALSE(event_router->IsWebPickerActiveForTesting(doc_id));
  EXPECT_FALSE(event_router->HasCandidateObserverForTesting());

  // 4. Re-activate `gemini_tab`: observers stay active across 1-of-2 port
  //    disconnects, then tear down on disconnecting the last port.
  ActivateTabHandle(gemini_tab->GetHandle());
  EXPECT_THAT(
      SendExternalMessage(gemini_tab->GetContents(),
                          "glicPrivate.tabSharing.getPinCandidates", "{}")
          .ExtractString(),
      testing::HasSubstr(tab_a_id));
  EXPECT_TRUE(event_router->IsWebPickerActiveForTesting(doc_id));
  EXPECT_TRUE(event_router->HasCandidateObserverForTesting());

  ASSERT_TRUE(
      content::ExecJs(gemini_tab->GetContents(), "window.__p1.disconnect();"));
  EXPECT_THAT(SendExternalMessage(gemini_tab->GetContents(),
                                  "glicPrivate.tabSharing.getPinnedTabs", "{}")
                  .ExtractString(),
              testing::HasSubstr("tabs"));
  EXPECT_TRUE(event_router->IsWebPickerActiveForTesting(doc_id));
  EXPECT_TRUE(event_router->HasCandidateObserverForTesting());

  ASSERT_TRUE(
      content::ExecJs(gemini_tab->GetContents(), "window.__p2.disconnect();"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !event_router->IsWebPickerActiveForTesting(doc_id) &&
           !event_router->HasCandidateObserverForTesting();
  }));

  // 5. In-place blank-instance reuse on `switchConversation` (with 0 pinned
  //    tabs, as required by `SwitchWebTabConversation`) rotates zero-state
  //    opaque tab IDs and clears surfaced handles, and `resetState` tears down
  //    candidate observers.
  glic::GlicWebDocumentSession* pre_switch_session =
      glic::GlicWebDocumentSession::GetForCurrentDocument(
          gemini_tab->GetContents()->GetPrimaryMainFrame());
  ASSERT_TRUE(pre_switch_session);
  const std::optional<glic::InstanceId> pre_switch_instance_id =
      pre_switch_session->instance_id();
  ASSERT_TRUE(pre_switch_instance_id.has_value());

  SetupGeminiHostTab(gemini_tab->GetContents(), "conv-web-reset");
  EXPECT_EQ(pre_switch_session->instance_id(), pre_switch_instance_id);
  EXPECT_FALSE(
      event_router->IsWebCandidateSurfaced(doc_id, tab_a->GetHandle()));
  EXPECT_EQ(GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_a),
            std::nullopt);
  EXPECT_EQ(event_router->ResolveOpaqueTabId(doc_id, tab_a_id), std::nullopt);

  const std::string reset_candidates_json =
      SendExternalMessage(gemini_tab->GetContents(),
                          "glicPrivate.tabSharing.getPinCandidates", "{}")
          .ExtractString();
  const std::optional<std::string> tab_a_reset_id =
      GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_a);
  ASSERT_TRUE(tab_a_reset_id.has_value());
  EXPECT_NE(*tab_a_reset_id, tab_a_id);
  EXPECT_THAT(reset_candidates_json, testing::HasSubstr(*tab_a_reset_id));
  EXPECT_TRUE(event_router->IsWebPickerActiveForTesting(doc_id));
  EXPECT_TRUE(event_router->HasCandidateObserverForTesting());

  EXPECT_THAT(SendExternalMessage(gemini_tab->GetContents(),
                                  "glicPrivate.tabSharing.resetState", "{}")
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !event_router->IsWebPickerActiveForTesting(doc_id) &&
           !event_router->HasCandidateObserverForTesting();
  }));

  // 6. `switchConversation` clears `web_picker_active`, surfaced handles,
  //    opaque tab IDs, and observers for that tab without affecting a second
  //    Gemini tab.
  tabs::TabInterface* gemini_tab_2 = OpenNewTab(GeminiHostUrl());
  ASSERT_TRUE(gemini_tab_2);
  SetupGeminiHostTab(gemini_tab_2->GetContents(), "conv-web-tab2");
  const std::string doc_id_2 =
      ExtensionApiFrameIdMap::GetDocumentId(
          gemini_tab_2->GetContents()->GetPrimaryMainFrame())
          .ToString();
  const std::string tab2_candidates_json =
      SendExternalMessage(gemini_tab_2->GetContents(),
                          "glicPrivate.tabSharing.getPinCandidates", "{}")
          .ExtractString();
  const std::optional<std::string> tab_a_id_2 =
      GetExistingOpaqueTabId(gemini_tab_2->GetContents(), tab_a);
  ASSERT_TRUE(tab_a_id_2.has_value());
  EXPECT_NE(*tab_a_id_2, *tab_a_reset_id);
  EXPECT_THAT(tab2_candidates_json, testing::HasSubstr(*tab_a_id_2));
  EXPECT_TRUE(event_router->IsWebPickerActiveForTesting(doc_id_2));

  ActivateTabHandle(gemini_tab->GetHandle());
  EXPECT_THAT(
      SendExternalMessage(gemini_tab->GetContents(),
                          "glicPrivate.tabSharing.getPinCandidates", "{}")
          .ExtractString(),
      testing::HasSubstr(*tab_a_reset_id));
  EXPECT_TRUE(event_router->IsWebPickerActiveForTesting(doc_id));

  EXPECT_THAT(SendExternalMessage(gemini_tab->GetContents(),
                                  "glicPrivate.switchConversation",
                                  R"({"conversationId":"conv-web-reset-2"})")
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));
  EXPECT_FALSE(event_router->IsWebPickerActiveForTesting(doc_id));
  EXPECT_FALSE(
      event_router->IsWebCandidateSurfaced(doc_id, tab_a->GetHandle()));
  EXPECT_EQ(GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_a),
            std::nullopt);
  EXPECT_EQ(GetExistingOpaqueTabId(gemini_tab_2->GetContents(), tab_a),
            tab_a_id_2);
  EXPECT_TRUE(event_router->IsWebPickerActiveForTesting(doc_id_2));

  EXPECT_THAT(SendExternalMessage(gemini_tab_2->GetContents(),
                                  "glicPrivate.switchConversation",
                                  R"({"conversationId":"conv-web-tab2-2"})")
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !event_router->IsWebPickerActiveForTesting(doc_id_2) &&
           !event_router->HasCandidateObserverForTesting();
  }));
}

// Regression test: navigating a Gemini tab with an active `kWeb` picker into
// BFCache clears `web_picker_active` and surfaced handles cleanly without
// spinning the UI thread, and rejects subsequent SW calls using the stale
// BFCached `documentId`.
IN_PROC_BROWSER_TEST_F(GlicExtensionTabPickerWebModeBfCacheBrowserTest,
                       BfCacheDeactivationClearsWebPickerWithoutSpinning) {
  tabs::TabInterface* tab_a = GetActiveTab();
  ASSERT_TRUE(tab_a);
  ASSERT_TRUE(NavigateToURL(tab_a->GetContents(), AlphaUrl()));

  tabs::TabInterface* gemini_tab = OpenNewTab(GeminiHostUrl());
  ASSERT_TRUE(gemini_tab);
  SetupGeminiHostTab(gemini_tab->GetContents(), "conv-web-bfcache");

  content::RenderFrameHostWrapper old_rfh(
      gemini_tab->GetContents()->GetPrimaryMainFrame());
  const std::string old_doc_id =
      ExtensionApiFrameIdMap::GetDocumentId(old_rfh.get()).ToString();

  const std::string bfcache_candidates_json =
      SendExternalMessage(gemini_tab->GetContents(),
                          "glicPrivate.tabSharing.getPinCandidates", "{}")
          .ExtractString();
  const std::optional<std::string> tab_a_opaque =
      GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_a);
  ASSERT_TRUE(tab_a_opaque.has_value());
  const std::string tab_a_id = *tab_a_opaque;
  EXPECT_THAT(bfcache_candidates_json, testing::HasSubstr(tab_a_id));

  ASSERT_TRUE(NavigateToURL(gemini_tab->GetContents(), BetaUrl()));
  ASSERT_FALSE(old_rfh.IsDestroyed());
  EXPECT_EQ(old_rfh->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kInBackForwardCache);

  tabs::TabInterface* tab_c = OpenNewTab(GammaUrl());
  ASSERT_TRUE(tab_c);

  const GlicPrivateTabSharingEventRouter* event_router =
      GlicPrivateTabSharingEventRouter::Get(profile());
  ASSERT_TRUE(event_router);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !event_router->IsWebPickerActiveForTesting(old_doc_id) &&
           !event_router->HasCandidateObserverForTesting();
  }));
  EXPECT_FALSE(
      event_router->IsWebCandidateSurfaced(old_doc_id, tab_a->GetHandle()));
  EXPECT_EQ(
      event_router->GetOpaqueTabIdForTesting(old_doc_id, tab_a->GetHandle()),
      std::nullopt);
  EXPECT_EQ(event_router->ResolveOpaqueTabId(old_doc_id, tab_a_id),
            std::nullopt);

  base::Value sw_res = BackgroundScriptExecutor::ExecuteScript(
      profile(), extension_misc::kGlicExtensionId,
      base::StringPrintf(
          R"((async () => {
            const capture = async (fn) => {
              try {
                await fn();
                return 'unexpected_ok';
              } catch (e) {
                return String(e);
              }
            };
            const r1 = await capture(
                () => chrome.glicPrivate.getPinCandidates('%s'));
            const r2 = await capture(
                () => chrome.glicPrivate.pinTabs('%s', ['%s']));
            chrome.test.sendScriptResult(r1 + ' | ' + r2);
          })())",
          old_doc_id.c_str(), old_doc_id.c_str(), tab_a_id.c_str()),
      BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
  EXPECT_EQ(sw_res.GetString(),
            "Error: local-invalid-document-id | "
            "Error: local-invalid-document-id");

  // Restore the exact same Gemini document from BFCache via `GoBack()` and
  // verify the pre-cache opaque `tab_a_id` is still rejected while
  // `getPinCandidates` mints a fresh token for `tab_a`.
  ActivateTabHandle(gemini_tab->GetHandle());
  content::TestNavigationObserver back_observer(gemini_tab->GetContents());
  gemini_tab->GetContents()->GetController().GoBack();
  back_observer.Wait();
  ASSERT_FALSE(old_rfh.IsDestroyed());
  ASSERT_EQ(gemini_tab->GetContents()->GetPrimaryMainFrame(), old_rfh.get());
  ASSERT_EQ(ExtensionApiFrameIdMap::GetDocumentId(
                gemini_tab->GetContents()->GetPrimaryMainFrame())
                .ToString(),
            old_doc_id);

  EXPECT_THAT(SendExternalMessage(
                  gemini_tab->GetContents(), "glicPrivate.tabSharing.pinTabs",
                  base::StringPrintf(R"({"tabIds":["%s"]})", tab_a_id.c_str()))
                  .ExtractString(),
              testing::HasSubstr("\"ok\":false"));

  const std::string restored_candidates_json =
      SendExternalMessage(gemini_tab->GetContents(),
                          "glicPrivate.tabSharing.getPinCandidates", "{}")
          .ExtractString();
  const std::optional<std::string> restored_tab_a_id =
      GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_a);
  ASSERT_TRUE(restored_tab_a_id.has_value());
  EXPECT_NE(*restored_tab_a_id, tab_a_id);
  EXPECT_THAT(restored_candidates_json, testing::HasSubstr(*restored_tab_a_id));
  EXPECT_EQ(event_router->ResolveOpaqueTabId(old_doc_id, tab_a_id),
            std::nullopt);
  EXPECT_EQ(event_router->ResolveOpaqueTabId(old_doc_id, *restored_tab_a_id),
            tab_a->GetHandle());
  EXPECT_THAT(SendExternalMessage(
                  gemini_tab->GetContents(), "glicPrivate.tabSharing.pinTabs",
                  base::StringPrintf(R"({"tabIds":["%s"]})", tab_a_id.c_str()))
                  .ExtractString(),
              testing::HasSubstr("\"ok\":false"));
}

}  // namespace
}  // namespace extensions
