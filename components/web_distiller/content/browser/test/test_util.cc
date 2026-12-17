// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/web_distiller/content/browser/test/test_util.h"

#include "base/base_paths.h"
#include "base/files/file_path.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "build/build_config.h"
#include "components/grit/components_resources.h"
#include "components/web_distiller/core/viewer.h"
#include "components/web_distiller/core/web_distiller_features.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/base/resource/resource_scale_factor.h"

namespace web_distiller {
namespace {

using base::FilePath;
using base::PathService;
using base::StrAppend;
using content::JsReplace;
using content::Referrer;
using content::WaitForLoadStop;
using content::WebContents;
using net::test_server::ControllableHttpResponse;
using net::test_server::EmbeddedTestServer;
using viewer::GetArticleTemplateHtml;

// The path of the distilled page URL relative to the EmbeddedTestServer's base
// directory. This file's contents are generated at test runtime; it is not a
// real file in the repository.
const char* kDistilledPagePath = "/distilled_page.html";

void SetUpTestServerWithoutStarting(EmbeddedTestServer* server) {
  FilePath root_dir;
  PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &root_dir);

  server->ServeFilesFromDirectory(
      root_dir.AppendASCII("components/web_distiller/core/javascript"));
  server->ServeFilesFromDirectory(
      root_dir.AppendASCII("components/test/data/web_distiller"));
  server->ServeFilesFromDirectory(
      root_dir.AppendASCII("third_party/node/node_modules/chai"));
  server->ServeFilesFromDirectory(
      root_dir.AppendASCII("third_party/node/node_modules/mocha"));
}

}  // namespace

FakeDistilledPage::FakeDistilledPage(EmbeddedTestServer* server)
    : response_(
          std::make_unique<ControllableHttpResponse>(server,
                                                     kDistilledPagePath)) {
  CHECK(!server->Started());

  // The distilled page HTML does not contain a script element loading this
  // file. On a real distilled page, this file is executed by
  // WebDistillerRequestViewBase::SendCommonJavaScript(); however, this method
  // is impractical to use in testing.
  AppendScriptFile("web_distiller_viewer.js");

  // Also load test helper scripts.
  AppendScriptFile("mocha.js");
  AppendScriptFile("test_util.js");
}

FakeDistilledPage::~FakeDistilledPage() = default;

void FakeDistilledPage::AppendScriptFile(const std::string& script_file) {
  scripts_.push_back(script_file);
}

void FakeDistilledPage::Load(EmbeddedTestServer* server,
                             WebContents* web_contents) {
  web_contents->GetController().LoadURL(server->GetURL(kDistilledPagePath),
                                        Referrer(), ui::PAGE_TRANSITION_TYPED,
                                        std::string());
  response_->WaitForRequest();
  response_->Send(net::HTTP_OK, "text/html", GetPageHtmlWithScripts());
  response_->Done();
  ASSERT_TRUE(WaitForLoadStop(web_contents));
}

std::string FakeDistilledPage::GetPageHtmlWithScripts() {
  std::string html = GetArticleTemplateHtml(
      mojom::Theme::kLight, mojom::FontFamily::kSansSerif, std::string());
  for (const std::string& file : scripts_) {
    if (file == "web_distiller_viewer.js") {
      // This file is handled separately below.
      continue;
    }
    StrAppend(&html, {JsReplace("<script src=$1></script>", file)});
  }

  // Special handling for web_distiller_viewer.js to allow for placeholder
  // replacement to align pinch zoom scaling with prefs UI.
  std::string viewer_js =
      ui::ResourceBundle::GetSharedInstance().LoadDataResourceString(
          IDR_WEB_DISTILLER_VIEWER_JS);

  std::string min_scale = "0.5";
  std::string max_scale = "2.0";
#if BUILDFLAG(IS_ANDROID)
  min_scale = "1.0";
  max_scale = "2.5";
#endif
  base::ReplaceFirstSubstringAfterOffset(&viewer_js, 0, "$MIN_SCALE",
                                         min_scale);
  base::ReplaceFirstSubstringAfterOffset(&viewer_js, 0, "$MAX_SCALE",
                                         max_scale);

  StrAppend(&html, {"<script>", viewer_js, "</script>"});

  return html;
}

void SetUpTestServer(EmbeddedTestServer* server) {
  SetUpTestServerWithoutStarting(server);
  ASSERT_TRUE(server->Start());
}

std::unique_ptr<FakeDistilledPage> SetUpTestServerWithDistilledPage(
    EmbeddedTestServer* server) {
  SetUpTestServerWithoutStarting(server);
  auto distilled_page = std::make_unique<FakeDistilledPage>(server);

  // CHECKs for server start instead of ASSERTs because ASSERT/EXPECT macros
  // only work in functions with a return type of void.
  CHECK(server->Start());
  return distilled_page;
}

void AddComponentsResources() {
  ui::ResourceBundle& resource_bundle = ui::ResourceBundle::GetSharedInstance();
  if (resource_bundle.HasDataResource(IDR_WEB_DISTILLER_JS)) {
    return;
  }

  FilePath pak_dir;
#if BUILDFLAG(IS_ANDROID)
  CHECK(PathService::Get(base::DIR_ANDROID_APP_DATA, &pak_dir));
  pak_dir = pak_dir.Append(FILE_PATH_LITERAL("paks"));
#elif BUILDFLAG(IS_MAC)
  PathService::Get(base::DIR_MODULE, &pak_dir);
#else
  PathService::Get(base::DIR_ASSETS, &pak_dir);
#endif  // BUILDFLAG(IS_ANDROID)
#if BUILDFLAG(IS_IOS)
  // On iOS, `content_shell.pak` already packs `components_strings_en-US.pak`,
  // so `components_tests_resources.pak` triggers duplicate resource DCHECKs.
  // Load only `components_resources.pak` for the non-string resources.
  FilePath pak_file =
      pak_dir.Append(FILE_PATH_LITERAL("components_resources.pak"));
#else
  FilePath pak_file =
      pak_dir.Append(FILE_PATH_LITERAL("components_tests_resources.pak"));
#endif
  resource_bundle.AddDataPackFromPath(pak_file, ui::kScaleFactorNone);
}

}  // namespace web_distiller
