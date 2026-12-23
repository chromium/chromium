// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/json/string_escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "chrome/browser/extensions/api/driver/driver_api_test_base.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/pwc/privileged_web_contents.h"
#include "chrome/browser/pwc/pwc_component_policy.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_features.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/prerender_test_util.h"
#include "extensions/common/extension.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace extensions {

namespace {

// getNavigableId(tabId) and getTabId(navigableId) map between extension tab IDs
// and WebDriver BiDi navigable IDs for top-level pages, same-origin iframes,
// and cross-origin (OOPIF) iframes, and remain consistent across cross-origin
// navigations.
IN_PROC_BROWSER_TEST_F(DriverApiTest, GetNavigableIdAndGetTabId) {
  ASSERT_TRUE(StartEmbeddedTestServer());
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);

  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(
      tab, embedded_test_server()->GetURL("a.com", "/title1.html")));
  content::RenderFrameHost* same_origin_frame =
      AddFrame(tab, embedded_test_server()->GetURL("a.com", "/title2.html"), 0);
  ASSERT_TRUE(same_origin_frame);
  content::RenderFrameHost* cross_origin_frame =
      AddFrame(tab, embedded_test_server()->GetURL("b.com", "/title2.html"), 1);
  ASSERT_TRUE(cross_origin_frame);

  const int tab_id = ExtensionTabUtil::GetTabId(tab);
  ASSERT_GE(tab_id, 0);

  // Open a BiDi session, wait for the mapper to finish attaching and restoring
  // all three frames (`session.new` does not wait for `CdpTarget.unblock()` to
  // attach existing OOPIFs or restore same-origin child frames via
  // `Page.getFrameTree`), and query `browsingContext.getTree`.
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_TRUE(CreateSession(*extension, 0));
  {
    const base::DictValue initial_tree =
        SendCommand(*extension, 0, "browsingContext.getTree");
    const base::ListValue* initial_contexts =
        initial_tree.FindListByDottedPath("result.contexts");
    ASSERT_TRUE(initial_contexts && initial_contexts->size() == 1u)
        << initial_tree;
    const std::optional<std::string_view> initial_top_id =
        (*initial_contexts)[0].GetDict().FindStr("context");
    ASSERT_TRUE(initial_top_id) << initial_tree;
    ASSERT_TRUE(WaitForContextCount(*extension, 0, *initial_top_id, 3u));
  }
  const base::DictValue tree =
      SendCommand(*extension, 0, "browsingContext.getTree");
  const base::ListValue* contexts =
      tree.FindListByDottedPath("result.contexts");
  ASSERT_TRUE(contexts && contexts->size() == 1u) << tree;
  const base::DictValue& top_context = (*contexts)[0].GetDict();
  const std::optional<std::string_view> top_id = top_context.FindStr("context");
  ASSERT_TRUE(top_id) << top_context;

  // getNavigableId resolves the tab id to the exact BiDi top-level context id.
  EXPECT_EQ(
      Evaluate(*extension, base::StringPrintf("getNavigableId(%d)", tab_id)),
      *top_id);

  // Callback form works too.
  EXPECT_EQ(
      Evaluate(
          *extension,
          base::StringPrintf(
              "new Promise(r => chrome.driver.getNavigableId(%d, r))", tab_id)),
      *top_id);

  // getTabId resolves the top-level navigable and both child frames to tab_id.
  EXPECT_EQ(Evaluate(*extension,
                     base::StrCat({"getTabId(",
                                   base::GetQuotedJSONString(*top_id), ")"})),
            base::NumberToString(tab_id));

  const base::ListValue* children = top_context.FindList("children");
  ASSERT_TRUE(children && children->size() == 2u) << top_context;
  for (const base::Value& child : *children) {
    const std::optional<std::string_view> child_id =
        child.GetDict().FindStr("context");
    ASSERT_TRUE(child_id) << child;
    EXPECT_NE(*child_id, *top_id);
    EXPECT_EQ(
        Evaluate(*extension,
                 base::StrCat(
                     {"getTabId(", base::GetQuotedJSONString(*child_id), ")"})),
        base::NumberToString(tab_id));
  }

  // Lowercase hex variant does not match (IDs are exact strings). Check the
  // top-level token and fall back to a child token in the ~3e-7 chance a
  // random 128-bit token contains only decimal digits.
  std::string case_sensitive_id;
  if (base::ToLowerASCII(*top_id) != *top_id) {
    case_sensitive_id = std::string(*top_id);
  } else {
    for (const base::Value& child : *children) {
      const std::optional<std::string_view> child_id =
          child.GetDict().FindStr("context");
      if (child_id && base::ToLowerASCII(*child_id) != *child_id) {
        case_sensitive_id = std::string(*child_id);
        break;
      }
    }
  }
  if (!case_sensitive_id.empty()) {
    const std::string lower_id = base::ToLowerASCII(case_sensitive_id);
    EXPECT_EQ(
        Evaluate(*extension,
                 base::StrCat(
                     {"getTabId(", base::GetQuotedJSONString(lower_id), ")"})),
        "error:Invalid navigable id.");
  }

  // Unknown/malformed IDs reject.
  EXPECT_EQ(Evaluate(*extension, "getNavigableId(-1)"),
            "error:No tab with id: -1.");
  EXPECT_EQ(Evaluate(*extension, "getNavigableId(-2)"),
            "error:No tab with id: -2.");
  EXPECT_EQ(Evaluate(*extension, "getNavigableId(999999)"),
            "error:No tab with id: 999999.");
  EXPECT_EQ(Evaluate(*extension, "getTabId('')"),
            "error:Invalid navigable id.");
  EXPECT_EQ(Evaluate(*extension, "getTabId('not-a-navigable')"),
            "error:Invalid navigable id.");
  const std::string unknown_token = base::UnguessableToken::Create().ToString();
  EXPECT_EQ(
      Evaluate(*extension,
               base::StrCat({"getTabId(",
                             base::GetQuotedJSONString(unknown_token), ")"})),
      base::StrCat({"error:No navigable with id: ", unknown_token, "."}));

  // The mapper's hidden WebContents is not hosted in a tab strip, so getTabId()
  // does not expose it. (`DriverApiPwcTabTest` covers the `IsPrivileged()`
  // guard in `driver_api.cc` for a privileged WebContents that is a tab.)
  const std::vector<content::WebContents*> mappers = GetPages(GURL(kMapperUrl));
  ASSERT_EQ(mappers.size(), 1u);
  const std::string mapper_token =
      mappers[0]->GetPrimaryMainFrame()->GetDevToolsFrameToken().ToString();
  EXPECT_EQ(
      Evaluate(*extension,
               base::StrCat({"getTabId(",
                             base::GetQuotedJSONString(mapper_token), ")"})),
      base::StrCat({"error:No navigable with id: ", mapper_token, "."}));

  // Cross-origin navigation keeps getNavigableId aligned with BiDi getTree.
  ASSERT_TRUE(NavigateToURL(
      tab, embedded_test_server()->GetURL("c.com", "/title1.html")));
  base::DictValue after_nav =
      SendCommand(*extension, 0, "browsingContext.getTree");
  const base::ListValue* after_contexts =
      after_nav.FindListByDottedPath("result.contexts");
  ASSERT_TRUE(after_contexts && after_contexts->size() == 1u) << after_nav;
  const std::optional<std::string_view> after_top_id =
      (*after_contexts)[0].GetDict().FindStr("context");
  ASSERT_TRUE(after_top_id);
  EXPECT_EQ(
      Evaluate(*extension, base::StringPrintf("getNavigableId(%d)", tab_id)),
      *after_top_id);
  EXPECT_EQ(
      Evaluate(*extension,
               base::StrCat({"getTabId(",
                             base::GetQuotedJSONString(*after_top_id), ")"})),
      base::NumberToString(tab_id));

  // Both functions also work from an extension page.
  content::RenderFrameHost* ext_frame =
      NavigateToURLInNewTab(extension->GetResourceURL("page.html"));
  ASSERT_TRUE(ext_frame);
  EXPECT_EQ(content::EvalJs(ext_frame,
                            base::StringPrintf("getNavigableId(%d)", tab_id)),
            *after_top_id);
  EXPECT_EQ(content::EvalJs(
                ext_frame,
                base::StrCat({"getTabId(",
                              base::GetQuotedJSONString(*after_top_id), ")"})),
            base::NumberToString(tab_id));
}

// Incognito tabs are visible to getNavigableId/getTabId only when the calling
// regular-profile extension is allowed in incognito.
IN_PROC_BROWSER_TEST_F(DriverApiTest,
                       GetNavigableIdAndGetTabIdIncognitoVisibility) {
  ASSERT_TRUE(StartEmbeddedTestServer());
  const Extension* regular_only = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(regular_only);
  const Extension* incognito_allowed =
      LoadTestExtension(kDriverManifest, {.allow_in_incognito = true});
  ASSERT_TRUE(incognito_allowed);

  content::WebContents* otr_tab = PlatformOpenURLOffTheRecord(
      profile(), embedded_test_server()->GetURL("/title1.html"));
  ASSERT_TRUE(otr_tab);
  const int otr_tab_id = ExtensionTabUtil::GetTabId(otr_tab);
  ASSERT_GE(otr_tab_id, 0);
  const std::string otr_navigable_id =
      otr_tab->GetPrimaryMainFrame()->GetDevToolsFrameToken().ToString();

  EXPECT_EQ(Evaluate(*regular_only,
                     base::StringPrintf("getNavigableId(%d)", otr_tab_id)),
            base::StringPrintf("error:No tab with id: %d.", otr_tab_id));
  EXPECT_EQ(
      Evaluate(
          *regular_only,
          base::StrCat(
              {"getTabId(", base::GetQuotedJSONString(otr_navigable_id), ")"})),
      base::StrCat({"error:No navigable with id: ", otr_navigable_id, "."}));

  EXPECT_EQ(Evaluate(*incognito_allowed,
                     base::StringPrintf("getNavigableId(%d)", otr_tab_id)),
            otr_navigable_id);
  EXPECT_EQ(Evaluate(*incognito_allowed,
                     base::StrCat({"getTabId(",
                                   base::GetQuotedJSONString(otr_navigable_id),
                                   ")"})),
            base::NumberToString(otr_tab_id));
}

// Frames inside inner WebContents (both non-privileged and privileged) are
// skipped by the inner-WebContents check (before `IsPrivileged()` applies) and
// do not resolve to the outer tab's ID, while sibling frames in the outer tab
// still do.
IN_PROC_BROWSER_TEST_F(DriverApiTest, GetTabIdIgnoresInnerWebContents) {
  ASSERT_TRUE(StartEmbeddedTestServer());
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);

  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(
      tab, embedded_test_server()->GetURL("a.com", "/title1.html")));
  const int tab_id = ExtensionTabUtil::GetTabId(tab);
  ASSERT_GE(tab_id, 0);

  content::RenderFrameHost* inner_host =
      AddFrame(tab, embedded_test_server()->GetURL("a.com", "/title2.html"), 0);
  ASSERT_TRUE(inner_host);
  content::RenderFrameHost* privileged_host =
      AddFrame(tab, embedded_test_server()->GetURL("a.com", "/title2.html"), 1);
  ASSERT_TRUE(privileged_host);
  content::RenderFrameHost* sibling_frame =
      AddFrame(tab, embedded_test_server()->GetURL("a.com", "/title3.html"), 2);
  ASSERT_TRUE(sibling_frame);

  // Attach a non-privileged inner WebContents containing a nested iframe.
  content::WebContents* inner_contents =
      content::CreateAndAttachInnerContents(inner_host);
  ASSERT_TRUE(inner_contents);
  ASSERT_FALSE(inner_contents->IsPrivileged());
  ASSERT_TRUE(NavigateToURL(
      inner_contents, embedded_test_server()->GetURL("b.com", "/title1.html")));
  content::RenderFrameHost* inner_child =
      AddFrame(inner_contents,
               embedded_test_server()->GetURL("b.com", "/title2.html"), 0);
  ASSERT_TRUE(inner_child);

  // Attach a privileged inner WebContents.
  content::WebContents::CreateParams privileged_params(profile());
  content::WebContents::PrivilegedParams marker;
  marker.feature_id = 42;
  privileged_params.privileged_params = marker;
  content::WebContents* privileged_inner =
      content::CreateAndAttachInnerContents(privileged_host, privileged_params);
  ASSERT_TRUE(privileged_inner);
  ASSERT_TRUE(privileged_inner->IsPrivileged());
  ASSERT_TRUE(NavigateToURL(privileged_inner, embedded_test_server()->GetURL(
                                                  "c.com", "/title1.html")));

  const std::string inner_main_token =
      inner_contents->GetPrimaryMainFrame()->GetDevToolsFrameToken().ToString();
  const std::string inner_child_token =
      inner_child->GetDevToolsFrameToken().ToString();
  const std::string privileged_token = privileged_inner->GetPrimaryMainFrame()
                                           ->GetDevToolsFrameToken()
                                           .ToString();
  const std::string top_token =
      tab->GetPrimaryMainFrame()->GetDevToolsFrameToken().ToString();
  const std::string sibling_token =
      sibling_frame->GetDevToolsFrameToken().ToString();

  EXPECT_EQ(
      Evaluate(
          *extension,
          base::StrCat(
              {"getTabId(", base::GetQuotedJSONString(inner_main_token), ")"})),
      base::StrCat({"error:No navigable with id: ", inner_main_token, "."}));
  EXPECT_EQ(
      Evaluate(
          *extension,
          base::StrCat({"getTabId(",
                        base::GetQuotedJSONString(inner_child_token), ")"})),
      base::StrCat({"error:No navigable with id: ", inner_child_token, "."}));
  EXPECT_EQ(
      Evaluate(
          *extension,
          base::StrCat(
              {"getTabId(", base::GetQuotedJSONString(privileged_token), ")"})),
      base::StrCat({"error:No navigable with id: ", privileged_token, "."}));
  EXPECT_EQ(Evaluate(*extension,
                     base::StrCat({"getTabId(",
                                   base::GetQuotedJSONString(top_token), ")"})),
            base::NumberToString(tab_id));
  EXPECT_EQ(
      Evaluate(*extension,
               base::StrCat({"getTabId(",
                             base::GetQuotedJSONString(sibling_token), ")"})),
      base::NumberToString(tab_id));
}

class DriverApiPwcTabTest : public DriverApiTest {
 private:
  base::test::ScopedFeatureList feature_list_{features::kAgentsPwcPanes};
};

// A tab that hosts an agent's PrivilegedWebContents is not exposed, even though
// it has a tab ID.
IN_PROC_BROWSER_TEST_F(DriverApiPwcTabTest,
                       GetNavigableIdAndGetTabIdIgnorePrivilegedTab) {
  ASSERT_TRUE(StartEmbeddedTestServer());
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);

  content::WebContents* ordinary_tab = GetActiveWebContents();
  const GURL url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(NavigateToURL(ordinary_tab, url));

  const std::vector<url::Origin> allowlist{url::Origin::Create(url)};
  std::unique_ptr<pwc::PrivilegedWebContents> pwc =
      pwc::PrivilegedWebContents::Create(
          pwc::PrivilegedComponent::kAgent, profile(),
          std::make_unique<pwc::FixedPwcPolicyDelegate>(
              /*navigation_allowlist=*/allowlist,
              /*capability_allowlist=*/std::vector<url::Origin>(),
              /*insecure_localhost_allowlist=*/allowlist),
          {.isolation_key = "agent"});
  content::WebContents* privileged_tab = pwc->web_contents();
  ASSERT_TRUE(NavigateToURL(privileged_tab, url));
  browser()->GetTabStripModel()->AppendWebContents(
      pwc::PrivilegedWebContents::ReleaseToTab(std::move(pwc)),
      /*foreground=*/false);

  const int privileged_tab_id = ExtensionTabUtil::GetTabId(privileged_tab);
  ASSERT_GE(privileged_tab_id, 0);
  EXPECT_EQ(Evaluate(*extension, base::StringPrintf("getNavigableId(%d)",
                                                    privileged_tab_id)),
            base::StringPrintf("error:No tab with id: %d.", privileged_tab_id));
  const std::string privileged_id =
      privileged_tab->GetPrimaryMainFrame()->GetDevToolsFrameToken().ToString();
  EXPECT_EQ(
      Evaluate(*extension,
               base::StrCat({"getTabId(",
                             base::GetQuotedJSONString(privileged_id), ")"})),
      base::StrCat({"error:No navigable with id: ", privileged_id, "."}));

  // A BiDi session only sees the ordinary tab.
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_TRUE(CreateSession(*extension, 0));
  const base::DictValue tree =
      SendCommand(*extension, 0, "browsingContext.getTree");
  const base::ListValue* contexts =
      tree.FindListByDottedPath("result.contexts");
  ASSERT_TRUE(contexts && contexts->size() == 1u) << tree;
  EXPECT_EQ(
      (*contexts)[0].GetDict().FindStr("context"),
      ordinary_tab->GetPrimaryMainFrame()->GetDevToolsFrameToken().ToString())
      << tree;
}

class DriverApiPrerenderTest : public DriverApiTest {
 public:
  DriverApiPrerenderTest()
      : prerender_helper_(
            base::BindRepeating(&DriverApiPrerenderTest::GetPrerenderTab,
                                base::Unretained(this))) {}

 protected:
  content::WebContents* GetPrerenderTab() { return GetActiveWebContents(); }

  content::test::PrerenderTestHelper prerender_helper_;
};

// Prerendered pages (both same-tab and prerender-into-new-tab) are excluded
// from chrome.driver.getNavigableId() and chrome.driver.getTabId().
IN_PROC_BROWSER_TEST_F(DriverApiPrerenderTest,
                       GetNavigableIdAndGetTabIdIgnorePrerender) {
  prerender_helper_.RegisterServerRequestMonitor(embedded_test_server());
  ASSERT_TRUE(StartEmbeddedTestServer());

  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);

  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(
      NavigateToURL(tab, embedded_test_server()->GetURL("/title1.html")));
  const std::string primary_id =
      tab->GetPrimaryMainFrame()->GetDevToolsFrameToken().ToString();

  // Same-tab prerender: its main frame token is not exposed via getTabId().
  const content::PrerenderHostId same_tab_host_id =
      prerender_helper_.AddPrerender(
          embedded_test_server()->GetURL("/title2.html"));
  ASSERT_TRUE(same_tab_host_id);
  content::RenderFrameHost* same_tab_rfh =
      prerender_helper_.GetPrerenderedMainFrameHost(same_tab_host_id);
  ASSERT_TRUE(same_tab_rfh);
  const std::string same_tab_prerender_id =
      same_tab_rfh->GetDevToolsFrameToken().ToString();
  ASSERT_NE(same_tab_prerender_id, primary_id);
  EXPECT_EQ(
      Evaluate(*extension,
               base::StrCat({"getTabId(",
                             base::GetQuotedJSONString(same_tab_prerender_id),
                             ")"})),
      base::StrCat(
          {"error:No navigable with id: ", same_tab_prerender_id, "."}));

  // Prerender-into-new-tab: neither its tab ID nor its frame token is exposed.
  const content::PrerenderHostId new_tab_host_id =
      prerender_helper_.AddPrerender(
          embedded_test_server()->GetURL("/title3.html"),
          /*eagerness=*/std::nullopt, "_blank");
  ASSERT_TRUE(new_tab_host_id);
  content::WebContents* prerender_wc =
      content::test::PrerenderTestHelper::GetPrerenderWebContents(
          new_tab_host_id);
  ASSERT_TRUE(prerender_wc);
  ASSERT_NE(prerender_wc, tab);
  const int prerender_tab_id = ExtensionTabUtil::GetTabId(prerender_wc);
  ASSERT_GE(prerender_tab_id, 0);
  EXPECT_EQ(
      Evaluate(*extension,
               base::StrCat({"getNavigableId(",
                             base::NumberToString(prerender_tab_id), ")"})),
      base::StrCat({"error:No tab with id: ",
                    base::NumberToString(prerender_tab_id), "."}));
  const std::string new_tab_prerender_id =
      prerender_wc->GetPrimaryMainFrame()->GetDevToolsFrameToken().ToString();
  EXPECT_EQ(
      Evaluate(
          *extension,
          base::StrCat({"getTabId(",
                        base::GetQuotedJSONString(new_tab_prerender_id), ")"})),
      base::StrCat(
          {"error:No navigable with id: ", new_tab_prerender_id, "."}));
}

}  // namespace

}  // namespace extensions
