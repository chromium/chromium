// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/test/test_future.h"
#include "base/uuid.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/download/download_prefs.h"
#include "chrome/browser/download/download_test_file_activity_observer.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/download/public/common/download_item.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/download_test_observer.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/download/download_prompt_status.h"
#endif

namespace policy {

namespace {

constexpr std::string_view kDownloadPathPrefix = "/download/";

std::unique_ptr<net::test_server::HttpResponse> HandleDownloadRequest(
    const net::test_server::HttpRequest& request) {
  if (!base::StartsWith(request.relative_url, kDownloadPathPrefix)) {
    return nullptr;
  }
  std::string filename(std::string_view(request.relative_url)
                           .substr(kDownloadPathPrefix.size()));
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content_type("text/plain");
  response->AddCustomHeader("Content-Disposition",
                            "attachment; filename=\"" + filename + "\"");
  response->set_content("auto-open policy test payload");
  return response;
}

download::DownloadItem* FindDownloadByUrl(content::DownloadManager* manager,
                                          const GURL& url) {
  content::DownloadManager::DownloadVector downloads;
  manager->GetAllDownloads(&downloads);
  for (download::DownloadItem* item : downloads) {
    if (item->GetURL() == url) {
      return item;
    }
  }
  return nullptr;
}

}  // namespace

class AutoOpenPolicyTest : public PolicyTest {
 protected:
  void SetUpOnMainThread() override {
    PolicyTest::SetUpOnMainThread();
    embedded_https_test_server().RegisterRequestHandler(
        base::BindRepeating(&HandleDownloadRequest));
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

  void SetAutoOpenPolicies(std::optional<base::ListValue> file_types,
                           std::optional<base::ListValue> allowed_urls) {
    PolicyMap policies;
    if (file_types.has_value()) {
      SetPolicy(&policies, key::kAutoOpenFileTypes,
                base::Value(std::move(*file_types)));
    }
    if (allowed_urls.has_value()) {
      SetPolicy(&policies, key::kAutoOpenAllowedForURLs,
                base::Value(std::move(*allowed_urls)));
    }
    UpdateProviderPolicy(policies);
  }
};

IN_PROC_BROWSER_TEST_F(AutoOpenPolicyTest,
                       AutoOpenAllowedForURLsFiltersDownloadPrefs) {
  DownloadPrefs* prefs =
      DownloadPrefs::FromBrowserContext(chrome_test_utils::GetProfile(this));
  const base::FilePath txt_file(FILE_PATH_LITERAL("report.txt"));
  const GURL a_url("https://a.com/report.txt");
  const GURL b_url("https://b.com/report.txt");
  const GURL a_blob("blob:https://a.com/12345678-1234-1234-1234-1234567890ab");
  const GURL b_blob("blob:https://b.com/12345678-1234-1234-1234-1234567890ab");

  // Unset policies do not auto-open by policy.
  EXPECT_FALSE(prefs->IsAutoOpenByPolicy(a_url, txt_file));
  EXPECT_FALSE(prefs->IsAutoOpenByPolicy(b_url, txt_file));

  // AutoOpenFileTypes alone applies to all origins.
  SetAutoOpenPolicies(base::ListValue().Append("txt"), std::nullopt);
  EXPECT_TRUE(prefs->IsAutoOpenByPolicy(a_url, txt_file));
  EXPECT_TRUE(prefs->IsAutoOpenByPolicy(b_url, txt_file));
  EXPECT_TRUE(prefs->IsAutoOpenByPolicy(a_blob, txt_file));
  EXPECT_TRUE(prefs->IsAutoOpenByPolicy(b_blob, txt_file));

  // Dynamic AutoOpenAllowedForURLs restricts auto-open to matching origins.
  SetAutoOpenPolicies(base::ListValue().Append("txt"),
                      base::ListValue().Append("a.com"));
  EXPECT_TRUE(prefs->IsAutoOpenByPolicy(a_url, txt_file));
  EXPECT_TRUE(prefs->IsAutoOpenByPolicy(a_blob, txt_file));
  EXPECT_FALSE(prefs->IsAutoOpenByPolicy(b_url, txt_file));
  EXPECT_FALSE(prefs->IsAutoOpenByPolicy(b_blob, txt_file));

  // Dynamically clearing policies disables auto-open by policy.
  UpdateProviderPolicy(PolicyMap());
  EXPECT_FALSE(prefs->IsAutoOpenByPolicy(a_url, txt_file));
  EXPECT_FALSE(prefs->IsAutoOpenByPolicy(b_url, txt_file));
}

IN_PROC_BROWSER_TEST_F(AutoOpenPolicyTest,
                       AutoOpenAllowedForURLsEndToEndDownload) {
  Profile* profile = chrome_test_utils::GetProfile(this);
  // Create the DownloadManager before attaching
  // DownloadTestFileActivityObserver so the test delegate wraps the active
  // manager.
  content::DownloadManager* download_manager = profile->GetDownloadManager();
  ASSERT_TRUE(download_manager);
  DownloadTestFileActivityObserver file_activity_observer(profile);

  profile->GetPrefs()->SetBoolean(prefs::kPromptForDownload, false);
#if BUILDFLAG(IS_ANDROID)
  profile->GetPrefs()->SetInteger(
      prefs::kPromptForDownloadAndroid,
      static_cast<int>(DownloadPromptStatus::DONT_SHOW));
#endif

  SetAutoOpenPolicies(base::ListValue().Append("txt"),
                      base::ListValue().Append("a.com"));

  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(content::NavigateToURL(web_contents, GURL("about:blank")));

  auto download_from_host = [this, download_manager, web_contents](
                                const char* host) -> download::DownloadItem* {
    std::string filename =
        base::Uuid::GenerateRandomV4().AsLowercaseString() + ".txt";
    GURL url = embedded_https_test_server().GetURL(
        host, base::StrCat({kDownloadPathPrefix, filename}));
    content::DownloadTestObserverTerminal observer(
        download_manager, 1,
        content::DownloadTestObserver::ON_DANGEROUS_DOWNLOAD_FAIL);
    if (!content::NavigateToURL(web_contents, url, GURL("about:blank"))) {
      ADD_FAILURE();
      return nullptr;
    }
    observer.WaitForFinished();
    return FindDownloadByUrl(download_manager, url);
  };

  auto delete_download_file = [](download::DownloadItem* item) {
    base::test::TestFuture<bool> delete_future;
    item->DeleteFile(delete_future.GetCallback());
    EXPECT_TRUE(delete_future.Get());
  };

  download::DownloadItem* allowed_item = download_from_host("a.com");
  ASSERT_TRUE(allowed_item);
  EXPECT_EQ(download::DownloadItem::COMPLETE, allowed_item->GetState());
  EXPECT_TRUE(allowed_item->GetAutoOpened());
  delete_download_file(allowed_item);

  download::DownloadItem* disallowed_item = download_from_host("b.com");
  ASSERT_TRUE(disallowed_item);
  EXPECT_EQ(download::DownloadItem::COMPLETE, disallowed_item->GetState());
  EXPECT_FALSE(disallowed_item->GetAutoOpened());
  delete_download_file(disallowed_item);
}

}  // namespace policy
