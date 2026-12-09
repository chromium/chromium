// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/file_picker_interceptor.h"
#include "chrome/browser/actor/tools/file_upload_tool_request.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/common/chrome_features.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/shared_types.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/default_handlers.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_f.h"
#include "url/gurl.h"

namespace actor {
namespace {

using ::content::EvalJs;

constexpr char kPageWithFileInput[] = "/actor/page_with_file_input.html";
constexpr char kPayloadPath[] = "/actor/upload_payload.txt";
constexpr char kPayloadContents[] = "actor upload payload\n";

// Host whose files may be uploaded, which are downloaded with the user's
// credentials. Files on any other host (e.g. example.com, bar.com) are
// rejected, unless kGlicActorFileUploadToolCredentialedHostsOnly is disabled.
constexpr char kCredentialedHost[] = "foo.com";

// Evaluates to the contents of the first file handed to the page.
constexpr char kFirstFileContents[] =
    "files_selected.then(() => "
    "document.getElementById('fileinput').files[0].text())";

class NoopFileSelectListener : public content::FileSelectListener {
 public:
  void FileSelected(std::vector<blink::mojom::FileChooserFileInfoPtr> files,
                    const base::FilePath& base_dir,
                    blink::mojom::FileChooserParams::Mode mode) override {}
  void FileSelectionCanceled() override {}

 private:
  ~NoopFileSelectListener() override = default;
};

// Records how a file chooser request was settled.
class RecordingFileSelectListener : public content::FileSelectListener {
 public:
  void FileSelected(std::vector<blink::mojom::FileChooserFileInfoPtr> files,
                    const base::FilePath& base_dir,
                    blink::mojom::FileChooserParams::Mode mode) override {
    selected_ = true;
  }
  void FileSelectionCanceled() override { canceled_ = true; }

  bool selected() const { return selected_; }
  bool canceled() const { return canceled_; }

 private:
  ~RecordingFileSelectListener() override = default;

  bool selected_ = false;
  bool canceled_ = false;
};

class ActorFileUploadToolBrowserTest : public ActorToolsTest {
 public:
  ActorFileUploadToolBrowserTest() {
    feature_list_.InitAndEnableFeatureWithParameters(
        kGlicActorFileUploadTool, {{"credentialed_hosts", kCredentialedHost}});
  }
  ~ActorFileUploadToolBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    // Provides /echoheader, /hung and /server-redirect.
    net::test_server::RegisterDefaultHandlers(&embedded_https_test_server());
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

 protected:
  // Navigates to the page with a file input and returns a request that uploads
  // `urls` into it.
  std::unique_ptr<ToolRequest> NavigateAndMakeUploadRequest(
      const std::vector<GURL>& urls) {
    std::vector<FileUploadSource> files;
    for (const GURL& file_url : urls) {
      files.emplace_back(file_url);
    }
    return NavigateAndMakeUploadRequestForSources(std::move(files));
  }

  // Navigates to the page with a file input and returns a request that uploads
  // `files` into it.
  std::unique_ptr<ToolRequest> NavigateAndMakeUploadRequestForSources(
      std::vector<FileUploadSource> files) {
    const GURL url =
        embedded_https_test_server().GetURL("example.com", kPageWithFileInput);
    if (!content::NavigateToURL(web_contents(), url)) {
      ADD_FAILURE() << "Failed to navigate to " << url;
      return nullptr;
    }

    std::optional<DomNode> input_node =
        GetDomNodeOnPage(*main_frame(), "input#fileinput");
    if (!input_node) {
      ADD_FAILURE() << "Could not find the file input";
      return nullptr;
    }
    PageTarget target(*std::move(input_node));

    return std::make_unique<FileUploadToolRequest>(
        ActorSurfaceHandle::From(active_tab()->GetHandle()), std::move(target),
        std::move(files));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// The file is downloaded, handed to the page in place of the file picker, and
// its contents are readable by the page.
IN_PROC_BROWSER_TEST_F(ActorFileUploadToolBrowserTest, UploadsFileFromUrl) {
  const GURL payload_url =
      embedded_https_test_server().GetURL(kCredentialedHost, kPayloadPath);
  std::unique_ptr<ToolRequest> action =
      NavigateAndMakeUploadRequest({payload_url});
  ASSERT_TRUE(action);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  // `files_selected` resolves once the input's change event has fired.
  EXPECT_EQ(base::StrCat({"upload_payload.txt|",
                          base::NumberToString(sizeof(kPayloadContents) - 1),
                          "|", kPayloadContents}),
            EvalJs(web_contents(), "files_selected").ExtractString());

  // The real path of the staged file must not be exposed to the page.
  EXPECT_EQ("", EvalJs(web_contents(),
                       "document.getElementById('fileinput').files[0].webkitRe"
                       "lativePath")
                    .ExtractString());
}

// Multiple files can be uploaded to a `multiple` input in one action.
IN_PROC_BROWSER_TEST_F(ActorFileUploadToolBrowserTest, UploadsMultipleFiles) {
  const GURL payload_url =
      embedded_https_test_server().GetURL(kCredentialedHost, kPayloadPath);
  std::unique_ptr<ToolRequest> action =
      NavigateAndMakeUploadRequest({payload_url, payload_url});
  ASSERT_TRUE(action);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(2, EvalJs(web_contents(),
                      "files_selected.then(() => "
                      "document.getElementById('fileinput').files.length)")
                   .ExtractInt());
}

// A file name containing characters that are significant in URLs reaches the
// page unchanged: it is neither cut off at '#' nor decoded at '%', and the
// file's contents are still readable.
IN_PROC_BROWSER_TEST_F(ActorFileUploadToolBrowserTest,
                       PreservesUrlSignificantCharactersInFileName) {
  constexpr char kFileName[] = "Q&A #1 100%2F.txt";
  std::vector<FileUploadSource> files;
  files.emplace_back(
      embedded_https_test_server().GetURL(kCredentialedHost, kPayloadPath),
      kFileName);
  std::unique_ptr<ToolRequest> action =
      NavigateAndMakeUploadRequestForSources(std::move(files));
  ASSERT_TRUE(action);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(base::StrCat({kFileName, "|",
                          base::NumberToString(sizeof(kPayloadContents) - 1),
                          "|", kPayloadContents}),
            EvalJs(web_contents(), "files_selected").ExtractString());
}

// The files are staged for the document holding the target, so an input in a
// cross-site iframe receives them.
IN_PROC_BROWSER_TEST_F(ActorFileUploadToolBrowserTest,
                       UploadsFileIntoSubframe) {
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(), embedded_https_test_server().GetURL(
                          "example.com", "/actor/positioned_iframe.html")));
  ASSERT_TRUE(content::NavigateIframeToURL(
      web_contents(), "iframe",
      embedded_https_test_server().GetURL("bar.com", kPageWithFileInput)));
  content::RenderFrameHost* subframe = content::ChildFrameAt(main_frame(), 0);
  ASSERT_TRUE(subframe);

  std::optional<DomNode> input_node =
      GetDomNodeOnPage(*subframe, "input#fileinput");
  ASSERT_TRUE(input_node);
  PageTarget target(*std::move(input_node));
  std::vector<FileUploadSource> files;
  files.emplace_back(
      embedded_https_test_server().GetURL(kCredentialedHost, kPayloadPath));
  std::unique_ptr<ToolRequest> action = std::make_unique<FileUploadToolRequest>(
      ActorSurfaceHandle::From(active_tab()->GetHandle()), std::move(target),
      std::move(files));

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(base::StrCat({"upload_payload.txt|",
                          base::NumberToString(sizeof(kPayloadContents) - 1),
                          "|", kPayloadContents}),
            EvalJs(subframe, "files_selected").ExtractString());
}

// If the document holding the target is gone by the time the files are staged,
// the action fails rather than handing the files to another document.
IN_PROC_BROWSER_TEST_F(ActorFileUploadToolBrowserTest,
                       FailsWhenTargetDocumentIsGone) {
  const GURL payload_url =
      embedded_https_test_server().GetURL(kCredentialedHost, kPayloadPath);
  std::unique_ptr<ToolRequest> action =
      NavigateAndMakeUploadRequest({payload_url});
  ASSERT_TRUE(action);

  // Loading the page again replaces the document the target was taken from.
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      embedded_https_test_server().GetURL("example.com", kPageWithFileInput)));

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kFrameWentAway);

  EXPECT_EQ(0, EvalJs(web_contents(),
                      "document.getElementById('fileinput').files.length")
                   .ExtractInt());
}

// A URL that cannot be fetched fails the action, and nothing is handed to the
// page.
IN_PROC_BROWSER_TEST_F(ActorFileUploadToolBrowserTest, FailedDownloadFails) {
  const GURL missing_url = embedded_https_test_server().GetURL(
      kCredentialedHost, "/actor/does_not_exist.txt");
  std::unique_ptr<ToolRequest> action =
      NavigateAndMakeUploadRequest({missing_url});
  ASSERT_TRUE(action);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kFileUploadDownloadFailed);

  EXPECT_EQ(0, EvalJs(web_contents(),
                      "document.getElementById('fileinput').files.length")
                   .ExtractInt());
}

// A failed download fails the action right away: the other downloads are
// cancelled rather than waited for.
IN_PROC_BROWSER_TEST_F(ActorFileUploadToolBrowserTest,
                       FailedDownloadCancelsOtherDownloads) {
  // The server never responds to /hung, so the action can only complete if it
  // does not wait for that download.
  const GURL hung_url =
      embedded_https_test_server().GetURL(kCredentialedHost, "/hung");
  const GURL missing_url = embedded_https_test_server().GetURL(
      kCredentialedHost, "/actor/does_not_exist.txt");
  std::unique_ptr<ToolRequest> action =
      NavigateAndMakeUploadRequest({hung_url, missing_url});
  ASSERT_TRUE(action);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kFileUploadDownloadFailed);

  EXPECT_EQ(0, EvalJs(web_contents(),
                      "document.getElementById('fileinput').files.length")
                   .ExtractInt());
}

// Files on a credentialed host are downloaded with the user's cookies,
// including SameSite ones, since the host only serves a file to its owner.
IN_PROC_BROWSER_TEST_F(ActorFileUploadToolBrowserTest,
                       SendsCookiesToCredentialedHost) {
  const GURL file_url = embedded_https_test_server().GetURL(
      kCredentialedHost, "/echoheader?Cookie");
  ASSERT_TRUE(content::SetCookie(web_contents()->GetBrowserContext(), file_url,
                                 "auth=1; Secure; SameSite=Lax"));
  std::unique_ptr<ToolRequest> action =
      NavigateAndMakeUploadRequest({file_url});
  ASSERT_TRUE(action);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ("auth=1", EvalJs(web_contents(), kFirstFileContents));
}

// Files on any other host are rejected, and nothing is handed to the page.
IN_PROC_BROWSER_TEST_F(ActorFileUploadToolBrowserTest,
                       RejectsFilesOnOtherHosts) {
  const GURL file_url =
      embedded_https_test_server().GetURL("bar.com", kPayloadPath);
  std::unique_ptr<ToolRequest> action =
      NavigateAndMakeUploadRequest({file_url});
  ASSERT_TRUE(action);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kFileUploadUnauthorizedFile);

  EXPECT_EQ(0, EvalJs(web_contents(),
                      "document.getElementById('fileinput').files.length")
                   .ExtractInt());
}

// Redirects are not followed, so a download that is redirected fails, and
// nothing is handed to the page.
IN_PROC_BROWSER_TEST_F(ActorFileUploadToolBrowserTest,
                       RedirectedDownloadFails) {
  const GURL payload_url =
      embedded_https_test_server().GetURL("bar.com", kPayloadPath);
  const GURL file_url = embedded_https_test_server().GetURL(
      kCredentialedHost,
      base::StrCat({"/server-redirect?", payload_url.spec()}));
  std::unique_ptr<ToolRequest> action =
      NavigateAndMakeUploadRequest({file_url});
  ASSERT_TRUE(action);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kFileUploadDownloadFailed);

  EXPECT_EQ(0, EvalJs(web_contents(),
                      "document.getElementById('fileinput').files.length")
                   .ExtractInt());
}

// Choosers opened after the staged files have been consumed are not answered
// with them a second time. Since the task still controls the tab, the chooser
// is suppressed instead (see `kGlicActorBlockFilePicker`).
IN_PROC_BROWSER_TEST_F(ActorFileUploadToolBrowserTest,
                       StagingIsConsumedOnlyOnce) {
  const GURL payload_url =
      embedded_https_test_server().GetURL(kCredentialedHost, kPayloadPath);
  std::unique_ptr<ToolRequest> action =
      NavigateAndMakeUploadRequest({payload_url});
  ASSERT_TRUE(action);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);
  ASSERT_FALSE(
      EvalJs(web_contents(), "files_selected").ExtractString().empty());
  EXPECT_FALSE(FilePickerInterceptor::FromWebContents(web_contents()));

  auto recording_listener = base::MakeRefCounted<RecordingFileSelectListener>();
  scoped_refptr<content::FileSelectListener> listener = recording_listener;
  blink::mojom::FileChooserParams params;
  params.mode = blink::mojom::FileChooserParams::Mode::kOpen;
  // Defaults to true, which the interceptor always declines; clear it so that
  // only the consumed staging can cause the request to be declined.
  params.need_local_path = false;
  EXPECT_TRUE(MaybeInterceptFileChooser(*main_frame(), listener, params));
  EXPECT_FALSE(listener);
  EXPECT_FALSE(recording_listener->selected());
  EXPECT_TRUE(recording_listener->canceled());
}

// Limits each downloaded file to the size of the payload.
class ActorFileUploadToolMaxFileSizeBrowserTest
    : public ActorFileUploadToolBrowserTest {
 public:
  ActorFileUploadToolMaxFileSizeBrowserTest() {
    // These parameters replace those set by ActorFileUploadToolBrowserTest, so
    // the credentialed host is repeated.
    feature_list_.InitAndEnableFeatureWithParameters(
        kGlicActorFileUploadTool,
        {{"credentialed_hosts", kCredentialedHost},
         {"max_file_size_bytes",
          base::NumberToString(sizeof(kPayloadContents) - 1)}});
  }
  ~ActorFileUploadToolMaxFileSizeBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

// A file exactly as large as the maximum size is uploaded.
IN_PROC_BROWSER_TEST_F(ActorFileUploadToolMaxFileSizeBrowserTest,
                       UploadsFileAtMaxFileSize) {
  const GURL payload_url =
      embedded_https_test_server().GetURL(kCredentialedHost, kPayloadPath);
  std::unique_ptr<ToolRequest> action =
      NavigateAndMakeUploadRequest({payload_url});
  ASSERT_TRUE(action);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(kPayloadContents, EvalJs(web_contents(), kFirstFileContents));
}

// A file larger than the maximum size fails the action, even when the other
// files are within it, and nothing is handed to the page.
IN_PROC_BROWSER_TEST_F(ActorFileUploadToolMaxFileSizeBrowserTest,
                       OversizedDownloadFails) {
  const GURL payload_url =
      embedded_https_test_server().GetURL(kCredentialedHost, kPayloadPath);
  // The page is much larger than the payload.
  const GURL oversized_url = embedded_https_test_server().GetURL(
      kCredentialedHost, kPageWithFileInput);
  std::unique_ptr<ToolRequest> action =
      NavigateAndMakeUploadRequest({payload_url, oversized_url});
  ASSERT_TRUE(action);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kFileUploadDownloadFailed);

  EXPECT_EQ(0, EvalJs(web_contents(),
                      "document.getElementById('fileinput').files.length")
                   .ExtractInt());
}

// Fixture that registers slow controllable download endpoints before the HTTPS
// test server starts accepting connections.
class ActorFileUploadToolToctouBrowserTest
    : public ActorFileUploadToolBrowserTest {
 public:
  ActorFileUploadToolToctouBrowserTest() {
    toctou_feature_list_.InitAndEnableFeature(
        features::kGlicActorToctouValidation);
  }

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    net::test_server::RegisterDefaultHandlers(&embedded_https_test_server());
    slow_race_response_ =
        std::make_unique<net::test_server::ControllableHttpResponse>(
            &embedded_https_test_server(), "/slow_race_payload.txt");
    slow_overlay_response_ =
        std::make_unique<net::test_server::ControllableHttpResponse>(
            &embedded_https_test_server(), "/slow_overlay_payload.txt");
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

 protected:
  std::unique_ptr<net::test_server::ControllableHttpResponse>
      slow_race_response_;
  std::unique_ptr<net::test_server::ControllableHttpResponse>
      slow_overlay_response_;

 private:
  base::test::ScopedFeatureList toctou_feature_list_;
};

// Verifies coordinate TOCTOU validation before and after async download, and
// ensures FilePickerInterceptor is removed immediately when the follow-up
// ClickTool fails.
IN_PROC_BROWSER_TEST_F(ActorFileUploadToolToctouBrowserTest,
                       RejectsCoordinateToctouAndCleansUpInterceptor) {
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      embedded_https_test_server().GetURL("example.com", kPageWithFileInput)));
  GetPageApc();

  const gfx::RectF input_rect =
      GetBoundingClientRect(*main_frame(), "#fileinput");
  const gfx::Point target_point(static_cast<int>(input_rect.CenterPoint().x()),
                                static_cast<int>(input_rect.CenterPoint().y()));

#if !BUILDFLAG(IS_CHROMEOS)
  // 1. A cross-origin iframe sliding over `(x, y)` during the async download is
  // rejected before `FilePickerInterceptor::Install()` runs.
  const GURL subframe_url =
      embedded_https_test_server().GetURL("bar.com", kPageWithFileInput);
  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      content::JsReplace(
          "new Promise(resolve => {"
          "  const f = document.createElement('iframe');"
          "  f.id = 'evil_frame';"
          "  f.style = 'position:fixed;left:400px;top:400px;width:200px;"
          "height:200px;border:0;z-index:9999';"
          "  f.onload = () => resolve(true);"
          "  f.src = $1;"
          "  document.body.appendChild(f);"
          "});",
          subframe_url)));

  content::RenderFrameHost* subframe = content::ChildFrameAt(main_frame(), 0);
  ASSERT_TRUE(subframe);
  GetPageApc();

  const GURL slow_race_url = embedded_https_test_server().GetURL(
      kCredentialedHost, "/slow_race_payload.txt");
  std::unique_ptr<ToolRequest> race_action =
      std::make_unique<FileUploadToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          PageTarget(target_point),
          std::vector<FileUploadSource>{FileUploadSource(slow_race_url)});

  ActResultFuture race_result;
  actor_task().Act(ToRequestList(race_action), race_result.GetCallback());

  slow_race_response_->WaitForRequest();
  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "const f = document.getElementById('evil_frame');"
                              "f.style.left = '0px'; f.style.top = '0px';"));

  content::RenderWidgetHost* subframe_rwh = subframe->GetRenderWidgetHost();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return web_contents()->FindWidgetAtPoint(gfx::PointF(target_point)) ==
           subframe_rwh;
  }));

  slow_race_response_->Send(
      "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n"
      "Content-Length: 12\r\n\r\nprivate_data");
  slow_race_response_->Done();

  ExpectErrorResult(
      race_result,
      mojom::ActionResultCode::kFrameLocationChangedSinceObservation);
  EXPECT_EQ(nullptr, FilePickerInterceptor::FromWebContents(web_contents()));
  EXPECT_EQ(
      0, EvalJs(subframe, "document.getElementById('fileinput').files.length")
             .ExtractInt());
#endif  // !BUILDFLAG(IS_CHROMEOS)

  // 2. Same-document overlay obscuring `#fileinput` causes the follow-up
  // `ClickTool` to fail after `FilePickerInterceptor::Install()`, and
  // sequence-failure cleanup immediately removes `FilePickerInterceptor`.
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      embedded_https_test_server().GetURL("example.com", kPageWithFileInput)));
  GetPageApc();

  const GURL slow_overlay_url = embedded_https_test_server().GetURL(
      kCredentialedHost, "/slow_overlay_payload.txt");
  std::unique_ptr<ToolRequest> overlay_action =
      std::make_unique<FileUploadToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          PageTarget(target_point),
          std::vector<FileUploadSource>{FileUploadSource(slow_overlay_url)});

  ActResultFuture overlay_result;
  actor_task().Act(ToRequestList(overlay_action), overlay_result.GetCallback());

  slow_overlay_response_->WaitForRequest();
  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      "const d = document.createElement('div');"
      "d.style = 'position:fixed;left:0;top:0;width:300px;height:300px;"
      "background:white;z-index:9999';"
      "document.body.appendChild(d);"));

  slow_overlay_response_->Send(
      "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n"
      "Content-Length: 12\r\n\r\nprivate_data");
  slow_overlay_response_->Done();

  ExpectErrorResult(overlay_result,
                    mojom::ActionResultCode::kObservedTargetElementChanged);
  EXPECT_EQ(nullptr, FilePickerInterceptor::FromWebContents(web_contents()));
}

// Lets files on any host be uploaded, not only those on the credentialed host.
class ActorFileUploadToolAnyHostBrowserTest
    : public ActorFileUploadToolBrowserTest {
 public:
  ActorFileUploadToolAnyHostBrowserTest() {
    feature_list_.InitAndDisableFeature(
        kGlicActorFileUploadToolCredentialedHostsOnly);
  }
  ~ActorFileUploadToolAnyHostBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Files on any other host are downloaded without the user's cookies, since the
// contents are handed to the page.
IN_PROC_BROWSER_TEST_F(ActorFileUploadToolAnyHostBrowserTest,
                       OmitsCookiesForOtherHosts) {
  const GURL file_url =
      embedded_https_test_server().GetURL("bar.com", "/echoheader?Cookie");
  ASSERT_TRUE(content::SetCookie(web_contents()->GetBrowserContext(), file_url,
                                 "auth=1; Secure; SameSite=None"));
  std::unique_ptr<ToolRequest> action =
      NavigateAndMakeUploadRequest({file_url});
  ASSERT_TRUE(action);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ("None", EvalJs(web_contents(), kFirstFileContents));
}

// Suppresses file choosers opened while the actor controls the tab
// (`kGlicActorBlockFilePicker` is enabled by default).
using ActorBlockFilePickerBrowserTest = ActorFileUploadToolBrowserTest;

// Clicking a file input fails the click instead of showing the native file
// picker, and the page sees the chooser as canceled.
IN_PROC_BROWSER_TEST_F(ActorBlockFilePickerBrowserTest,
                       ClickOnFileInputFailsAndSuppressesPicker) {
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      embedded_https_test_server().GetURL("example.com", kPageWithFileInput)));
  std::optional<int> input_id =
      content::GetDOMNodeId(*main_frame(), "input#fileinput");
  ASSERT_TRUE(input_id);

  std::unique_ptr<ToolRequest> click =
      MakeClickRequest(*main_frame(), input_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(click), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kFilePickerBlocked);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return EvalJs(web_contents(), "window.cancel_fired").ExtractBool();
  }));
  EXPECT_EQ(0, EvalJs(web_contents(),
                      "document.getElementById('fileinput').files.length")
                   .ExtractInt());
}

// The chooser opened by the file upload tool is still answered with the staged
// files rather than being suppressed.
IN_PROC_BROWSER_TEST_F(ActorBlockFilePickerBrowserTest,
                       FileUploadToolIsNotBlocked) {
  const GURL payload_url =
      embedded_https_test_server().GetURL(kCredentialedHost, kPayloadPath);
  std::unique_ptr<ToolRequest> action =
      NavigateAndMakeUploadRequest({payload_url});
  ASSERT_TRUE(action);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(kPayloadContents, EvalJs(web_contents(), kFirstFileContents));
}

// A chooser opened once the actor no longer controls the tab is left to the
// regular file picker path.
IN_PROC_BROWSER_TEST_F(ActorBlockFilePickerBrowserTest,
                       DoesNotBlockWhenTaskIsNotActing) {
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      embedded_https_test_server().GetURL("example.com", kPageWithFileInput)));

  base::test::TestFuture<mojom::ActionResultPtr> add_tab_result;
  actor_task().AddTab(active_tab()->GetHandle(), /*stop_task_on_detach=*/true,
                      add_tab_result.GetCallback());
  ASSERT_TRUE(IsOk(*add_tab_result.Get()));

  blink::mojom::FileChooserParams params;
  params.mode = blink::mojom::FileChooserParams::Mode::kOpen;

  // Blocked while the task controls the tab.
  auto acting_listener = base::MakeRefCounted<RecordingFileSelectListener>();
  scoped_refptr<content::FileSelectListener> listener = acting_listener;
  EXPECT_TRUE(MaybeInterceptFileChooser(*main_frame(), listener, params));
  EXPECT_FALSE(listener);
  EXPECT_TRUE(acting_listener->canceled());

  // Unblocked once the user takes over (task paused).
  actor_task().Pause(/*from_actor=*/false);
  listener = base::MakeRefCounted<NoopFileSelectListener>();
  EXPECT_FALSE(MaybeInterceptFileChooser(*main_frame(), listener, params));
  EXPECT_TRUE(listener);
}

// When `FilePickerInterceptor::HandleFileChooser()` declines a chooser (e.g. a
// `webkitdirectory` upload requiring a local path / unsupported mode),
// `MaybeInterceptFileChooser()` falls through to `MaybeBlockFileChooser()`: the
// chooser is canceled, the action fails with `kFilePickerBlocked`, and the
// staged files are cleaned up.
IN_PROC_BROWSER_TEST_F(ActorBlockFilePickerBrowserTest,
                       DeclinedStagingFallsThroughToBlock) {
  const GURL payload_url =
      embedded_https_test_server().GetURL(kCredentialedHost, kPayloadPath);
  std::unique_ptr<ToolRequest> action =
      NavigateAndMakeUploadRequest({payload_url});
  ASSERT_TRUE(action);
  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      "document.getElementById('fileinput').webkitdirectory = true;"));

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kFilePickerBlocked);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return EvalJs(web_contents(), "window.cancel_fired").ExtractBool();
  }));
  EXPECT_FALSE(FilePickerInterceptor::FromWebContents(web_contents()));
}

// Verifies file picker blocking under the default feature configuration, where
// `kGlicActorFileUploadTool` is disabled and `kGlicActorBlockFilePicker` is
// enabled by default.
class ActorBlockFilePickerWithoutUploadToolBrowserTest : public ActorToolsTest {
 public:
  ActorBlockFilePickerWithoutUploadToolBrowserTest() {
    feature_list_.InitAndDisableFeature(kGlicActorFileUploadTool);
  }
  ~ActorBlockFilePickerWithoutUploadToolBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ActorBlockFilePickerWithoutUploadToolBrowserTest,
                       ClickOnFileInputFailsAndSuppressesPicker) {
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      embedded_https_test_server().GetURL("example.com", kPageWithFileInput)));
  std::optional<int> input_id =
      content::GetDOMNodeId(*main_frame(), "input#fileinput");
  ASSERT_TRUE(input_id);

  std::unique_ptr<ToolRequest> click =
      MakeClickRequest(*main_frame(), input_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(click), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kFilePickerBlocked);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return EvalJs(web_contents(), "window.cancel_fired").ExtractBool();
  }));
}

// Verifies the kill switch: when `kGlicActorBlockFilePicker` is disabled,
// choosers are not suppressed even while an actor task controls the tab.
class ActorBlockFilePickerDisabledBrowserTest : public ActorToolsTest {
 public:
  ActorBlockFilePickerDisabledBrowserTest() {
    feature_list_.InitAndDisableFeature(kGlicActorBlockFilePicker);
  }
  ~ActorBlockFilePickerDisabledBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ActorBlockFilePickerDisabledBrowserTest,
                       DoesNotBlockWhenFeatureDisabled) {
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      embedded_https_test_server().GetURL("example.com", kPageWithFileInput)));

  base::test::TestFuture<mojom::ActionResultPtr> add_tab_result;
  actor_task().AddTab(active_tab()->GetHandle(), /*stop_task_on_detach=*/true,
                      add_tab_result.GetCallback());
  ASSERT_TRUE(IsOk(*add_tab_result.Get()));

  scoped_refptr<content::FileSelectListener> listener =
      base::MakeRefCounted<NoopFileSelectListener>();
  blink::mojom::FileChooserParams params;
  params.mode = blink::mojom::FileChooserParams::Mode::kOpen;
  EXPECT_FALSE(MaybeInterceptFileChooser(*main_frame(), listener, params));
  EXPECT_TRUE(listener);
}

}  // namespace
}  // namespace actor
