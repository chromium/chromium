// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/reporting/extension_actor_tracker.h"

#include <optional>
#include <string>

#include "base/memory/scoped_refptr.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/connectors/reporting/download_extension_actor_data.h"
#include "chrome/browser/extensions/api/tabs/tabs_api.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/policy/dm_token_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/download/public/common/download_item.h"
#include "components/download/public/common/download_source.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/enterprise/connectors/core/reporting_test_utils.h"
#include "components/policy/core/common/cloud/dm_token.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/download_test_observer.h"
#include "content/public/test/test_navigation_observer.h"
#include "extensions/browser/api/scripting/scripting_api.h"
#include "extensions/browser/api_test_utils.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace enterprise_connectors {

class ExtensionActorTrackerBrowserTest : public InProcessBrowserTest {
 public:
  ExtensionActorTrackerBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(
        kEnterpriseExtensionActorAttribution);
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
    test::SetOnSecurityEventReporting(browser()->GetProfile()->GetPrefs(),
                                      true);
  }

 protected:
  // Records the extension actor when a navigation starts.
  class ActorAtNavigationStartObserver : public content::WebContentsObserver {
   public:
    explicit ActorAtNavigationStartObserver(content::WebContents* web_contents)
        : content::WebContentsObserver(web_contents) {}

    void DidStartNavigation(content::NavigationHandle* handle) override {
      actor_ = ExtensionActorTracker::GetActiveActor(web_contents());
    }

    const std::optional<std::string>& actor() const { return actor_; }

   private:
    std::optional<std::string> actor_;
  };

  content::WebContents* web_contents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// The URL lookup reads the actor when the navigation starts, so tabs.update
// should set it before navigating.
IN_PROC_BROWSER_TEST_F(ExtensionActorTrackerBrowserTest,
                       TabsUpdateSetsActorBeforeNavigation) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));
  ActorAtNavigationStartObserver observer(web_contents());

  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Test").Build();
  auto function = base::MakeRefCounted<extensions::TabsUpdateFunction>();
  function->set_extension(extension.get());
  ASSERT_TRUE(extensions::api_test_utils::RunFunction(
      function.get(),
      base::StringPrintf(
          R"([%d, {"url": "%s"}])",
          extensions::ExtensionTabUtil::GetTabId(web_contents()),
          embedded_test_server()->GetURL("/title2.html").spec().c_str()),
      browser()->GetProfile(),
      extensions::api_test_utils::FunctionMode::kNone));
  ASSERT_TRUE(content::WaitForLoadStop(web_contents()));

  EXPECT_EQ(observer.actor(), extension->id());
}

// A script injected with scripting.executeScript can navigate the tab, so the
// actor should be set before the script runs.
IN_PROC_BROWSER_TEST_F(ExtensionActorTrackerBrowserTest,
                       ExecuteScriptSetsActorBeforeNavigation) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));
  ActorAtNavigationStartObserver observer(web_contents());

  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Test")
          .AddAPIPermission("scripting")
          .AddHostPermission("<all_urls>")
          .Build();
  extensions::ExtensionRegistrar::Get(browser()->GetProfile())
      ->AddExtension(extension);
  auto function =
      base::MakeRefCounted<extensions::ScriptingExecuteScriptFunction>();
  function->set_extension(extension.get());
  content::TestNavigationObserver navigation_observer(web_contents());
  ASSERT_TRUE(extensions::api_test_utils::RunFunction(
      function.get(),
      base::StringPrintf(
          R"([{"target": {"tabId": %d},
               "func": "() => { location.href = '/title2.html'; }"}])",
          extensions::ExtensionTabUtil::GetTabId(web_contents())),
      browser()->GetProfile(),
      extensions::api_test_utils::FunctionMode::kNone));
  navigation_observer.Wait();

  EXPECT_EQ(observer.actor(), extension->id());
}

// A script injected with scripting.executeScript can start a download from the
// page. The extension is saved on the download, so that it is still known when
// the download is reported.
// TODO(crbug.com/592003446): Failing on M160 ChromeOS (fixed on main by
// crrev.com/c/8890185 after branch point).
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_ExecuteScriptDownloadIsTagged \
  DISABLED_ExecuteScriptDownloadIsTagged
#else
#define MAYBE_ExecuteScriptDownloadIsTagged ExecuteScriptDownloadIsTagged
#endif
IN_PROC_BROWSER_TEST_F(ExtensionActorTrackerBrowserTest,
                       MAYBE_ExecuteScriptDownloadIsTagged) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));

  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Test")
          .AddAPIPermission("scripting")
          .AddHostPermission("<all_urls>")
          .Build();
  extensions::ExtensionRegistrar::Get(browser()->GetProfile())
      ->AddExtension(extension);
  auto function =
      base::MakeRefCounted<extensions::ScriptingExecuteScriptFunction>();
  function->set_extension(extension.get());
  content::DownloadManager* download_manager =
      browser()->GetProfile()->GetDownloadManager();
  content::DownloadTestObserverTerminal download_observer(
      download_manager, /*wait_count=*/1,
      content::DownloadTestObserver::ON_DANGEROUS_DOWNLOAD_FAIL);
  // Served with "Content-Disposition: attachment".
  ASSERT_TRUE(extensions::api_test_utils::RunFunction(
      function.get(),
      base::StringPrintf(
          R"([{"target": {"tabId": %d},
               "func": "() => { location.href = '/download-test3.gif'; }"}])",
          extensions::ExtensionTabUtil::GetTabId(web_contents())),
      browser()->GetProfile(),
      extensions::api_test_utils::FunctionMode::kNone));
  download_observer.WaitForFinished();

  content::DownloadManager::DownloadVector downloads;
  download_manager->GetAllDownloads(&downloads);
  ASSERT_EQ(1u, downloads.size());
  // The page requested the download, not the extension.
  EXPECT_EQ(url::Origin::Create(embedded_test_server()->base_url()),
            downloads[0]->GetRequestInitiator());
  EXPECT_EQ(extension->id(),
            DownloadExtensionActorData::Get(downloads[0].get()));
}

// The injected script can also click a link that has the `download` attribute.
// The renderer then requests the download itself instead of navigating to the
// file, and the extension is saved on that download too.
// TODO(crbug.com/592003446): Failing on M160 ChromeOS (fixed on main by
// crrev.com/c/8890185 after branch point).
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_ExecuteScriptAnchorDownloadIsTagged \
  DISABLED_ExecuteScriptAnchorDownloadIsTagged
#else
#define MAYBE_ExecuteScriptAnchorDownloadIsTagged \
  ExecuteScriptAnchorDownloadIsTagged
#endif
IN_PROC_BROWSER_TEST_F(ExtensionActorTrackerBrowserTest,
                       MAYBE_ExecuteScriptAnchorDownloadIsTagged) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));

  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Test")
          .AddAPIPermission("scripting")
          .AddHostPermission("<all_urls>")
          .Build();
  extensions::ExtensionRegistrar::Get(browser()->GetProfile())
      ->AddExtension(extension);
  auto function =
      base::MakeRefCounted<extensions::ScriptingExecuteScriptFunction>();
  function->set_extension(extension.get());
  content::DownloadManager* download_manager =
      browser()->GetProfile()->GetDownloadManager();
  content::DownloadTestObserverTerminal download_observer(
      download_manager, /*wait_count=*/1,
      content::DownloadTestObserver::ON_DANGEROUS_DOWNLOAD_FAIL);
  ASSERT_TRUE(extensions::api_test_utils::RunFunction(
      function.get(),
      base::StringPrintf(
          R"([{"target": {"tabId": %d}, "func": "() => {)"
          R"( const link = document.createElement('a');)"
          R"( link.href = '/download-test3.gif';)"
          R"( link.download = 'file.gif';)"
          R"( document.body.appendChild(link);)"
          R"( link.click(); }"}])",
          extensions::ExtensionTabUtil::GetTabId(web_contents())),
      browser()->GetProfile(),
      extensions::api_test_utils::FunctionMode::kNone));
  download_observer.WaitForFinished();

  content::DownloadManager::DownloadVector downloads;
  download_manager->GetAllDownloads(&downloads);
  ASSERT_EQ(1u, downloads.size());
  // The download is renderer-initiated, not a navigation.
  EXPECT_EQ(download::DownloadSource::FROM_RENDERER,
            downloads[0]->GetDownloadSource());
  EXPECT_EQ(extension->id(),
            DownloadExtensionActorData::Get(downloads[0].get()));
}

}  // namespace enterprise_connectors
