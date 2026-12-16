// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/base64.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/thread_restrictions.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/extensions/extension_apitest.h"
#include "chrome/browser/plugins/plugin_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/extensions/extension_constants.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/download/public/common/download_item.h"
#include "components/javascript_dialogs/app_modal_dialog_controller.h"
#include "components/javascript_dialogs/app_modal_dialog_queue.h"
#include "components/javascript_dialogs/app_modal_dialog_view.h"
#include "components/prefs/pref_service.h"
#include "components/version_info/channel.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/webui_config_map.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/download_test_observer.h"
#include "content/public/test/hit_test_region_observer.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_ui_browsertest_util.h"
#include "extensions/browser/mime_handler/mime_handler_registry.h"
#include "extensions/browser/mime_handler/mime_handler_stream_delegate.h"
#include "extensions/browser/mime_handler/mime_handler_stream_manager.h"
#include "extensions/browser/mime_handler/stream_container.h"
#include "extensions/browser/permissions/permissions_test_util.h"
#include "extensions/browser/permissions/permissions_updater.h"
#include "extensions/browser/permissions_manager.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/manifest_handlers/mime_types_handler.h"
#include "extensions/common/manifest_handlers/permissions_parser.h"
#include "extensions/common/url_pattern.h"
#include "extensions/common/url_pattern_set.h"
#include "extensions/test/permissions_manager_waiter.h"
#include "extensions/test/result_catcher.h"
#include "extensions/test/test_extension_dir.h"
#include "net/base/filename_util.h"
#include "net/base/net_errors.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "pdf/buildflags.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy_features.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/webui/untrusted_web_ui_browsertest_util.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(ENABLE_PDF)
#include "chrome/browser/pdf/pdf_extension_test_util.h"
#endif  // BUILDFLAG(ENABLE_PDF)

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/file_manager/file_manager_test_util.h"
#include "chrome/browser/ash/file_system_provider/fake_provided_file_system.h"
#include "chrome/browser/ash/fileapi/external_file_url_util.h"
#include "content/public/common/url_constants.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace extensions {

namespace {

constexpr char kPdfMimeType[] = "application/pdf";
constexpr char kTestExtensionDir[] = "generic_mime_handler";
constexpr char kTestPdfPath[] = "/test.pdf";
constexpr char kIframeHostPath[] = "/iframe_host.html";
constexpr char kHeaderProbePdfPath[] = "/header-probe.pdf";
constexpr char kAuthTokenHeaderName[] = "X-Auth-Token";
constexpr char kCspHeaderName[] = "Content-Security-Policy";
constexpr char kBlockedHost[] = "blocked.test";
constexpr char kReferencingPdfPath[] = "/referencing.pdf";
constexpr char kReferencedHost[] = "b.test";
constexpr char kReferencedPath[] = "/echo";
constexpr char kReferencedFileContent[] = "Referenced";
// What `fetch()` rejects with when the extension may not read the URL.
constexpr char kFetchBlockedError[] = "TypeError: Failed to fetch";
// The stream text handler.js records after reading its stream.
constexpr char kStreamTextScript[] = "window.streamText";

// A strict policy whose `default-src 'none'` would block the embedder
// document's inline styles and `fetch()` calls if it applied to that document.
constexpr char kStrictCspHeader[] =
    "default-src 'none'; img-src 'self'; media-src 'self'";

// Serves `pdf_body` at kHeaderProbePdfPath with a mix of response headers:
// CORS-safelisted ones (Content-Type via set_content_type, plus Cache-Control
// and Last-Modified) that a generic handler must still see, and a
// non-safelisted X-Auth-Token that must be filtered out. The response's
// `Content-Security-Policy: sandbox` must not block the handler, and the
// `StreamContainer` must still carry it. `pdf_body` is the real test.pdf, so
// the response body is a valid document rather than an ad-hoc literal (the
// test inspects only headers, so its exact bytes do not matter, but a valid
// PDF keeps the fixture honest).
std::unique_ptr<net::test_server::HttpResponse>
HandlePdfWithExtraResponseHeaders(
    const std::string& pdf_body,
    const net::test_server::HttpRequest& request) {
  // RegisterRequestHandler invokes every registered handler in turn; returning
  // nullptr for any other path lets the static-file handlers serve it.
  if (request.relative_url != kHeaderProbePdfPath) {
    return nullptr;
  }
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content_type(kPdfMimeType);
  response->AddCustomHeader("Cache-Control", "max-age=0");
  response->AddCustomHeader("Last-Modified", "Wed, 21 Oct 2026 07:28:00 GMT");
  response->AddCustomHeader(kAuthTokenHeaderName, "s3cr3t");
  response->AddCustomHeader(kCspHeaderName, "sandbox");
  response->set_content(pdf_body);
  return response;
}

// Returns a one-page PDF whose page links to `referenced_url`.
std::string BuildPdfReferencing(const GURL& referenced_url) {
  return base::StrCat(
      {"%PDF-1.4\n"
       "1 0 obj << /Type /Catalog /Pages 2 0 R >> endobj\n"
       "2 0 obj << /Type /Pages /Kids [3 0 R] /Count 1 >> endobj\n"
       "3 0 obj << /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200]"
       " /Annots [4 0 R] >> endobj\n"
       "4 0 obj << /Type /Annot /Subtype /Link /Rect [0 0 200 200]"
       " /A << /S /URI /URI (",
       referenced_url.spec(),
       ") >> >> endobj\n"
       "trailer << /Root 1 0 R >>\n"
       "%%EOF\n"});
}

// Serves at `kReferencingPdfPath` a PDF that links to `referenced_url`.
std::unique_ptr<net::test_server::HttpResponse> HandleReferencingPdf(
    const GURL& referenced_url,
    const net::test_server::HttpRequest& request) {
  if (request.relative_url != kReferencingPdfPath) {
    return nullptr;
  }
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_content_type(kPdfMimeType);
  response->set_content(BuildPdfReferencing(referenced_url));
  return response;
}

// A local PDF and the local file it links to.
struct LocalReferencingPdf {
  GURL pdf_url;
  GURL referenced_url;
  std::string pdf_body;
};

// Writes into `dir` a file that holds `kReferencedFileContent` and a PDF that
// links to it.
LocalReferencingPdf WriteLocalReferencingPdf(const base::FilePath& dir) {
  LocalReferencingPdf files;
  const base::FilePath referenced_path = dir.AppendASCII("referenced.txt");
  EXPECT_TRUE(base::WriteFile(referenced_path, kReferencedFileContent));
  files.referenced_url = net::FilePathToFileURL(referenced_path);
  files.pdf_body = BuildPdfReferencing(files.referenced_url);
  const base::FilePath pdf_path = dir.AppendASCII("referencing.pdf");
  EXPECT_TRUE(base::WriteFile(pdf_path, files.pdf_body));
  files.pdf_url = net::FilePathToFileURL(pdf_path);
  return files;
}

}  // namespace

class GenericMimeHandlerBrowserTest : public ExtensionApiTest {
 public:
  GenericMimeHandlerBrowserTest() {
    // kExtensionsMenuAccessControl makes user site blocks apply.
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{extensions_features::kApiMimeHandler,
                              extensions_features::
                                  kExtensionsMenuAccessControl},
        /*disabled_features=*/{});
  }

 protected:
  void SetUpOnMainThread() override {
    ExtensionApiTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    const base::FilePath test_data_dir =
        base::PathService::CheckedGet(chrome::DIR_TEST_DATA);
    // Serve the real test.pdf so the MIME handler routing sees an actual
    // application/pdf payload, and the extension's host pages (handler.html,
    // embed_host.html, empty.html) from the extension's fixture directory.
    embedded_test_server()->ServeFilesFromDirectory(
        test_data_dir.AppendASCII("pdf"));
    embedded_test_server()->ServeFilesFromDirectory(
        test_data_dir_.AppendASCII(kTestExtensionDir));
    // A real document, served as the probe response body and loaded by tests
    // that build their own PDF URL.
    {
      base::ScopedAllowBlockingForTesting allow_blocking;
      ASSERT_TRUE(base::ReadFileToString(
          test_data_dir_.AppendASCII(kTestExtensionDir).AppendASCII("test.pdf"),
          &test_pdf_bytes_));
    }
    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        &HandlePdfWithExtraResponseHeaders, test_pdf_bytes_));
    // The referencing PDF links to a URL that holds the server's port.
    ASSERT_TRUE(InitializeEmbeddedTestServer());
    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        &HandleReferencingPdf,
        embedded_test_server()->GetURL(kReferencedHost, kReferencedPath)));
    EmbeddedTestServerAcceptConnections();
  }

  // Returns the highest-precedence candidate for `mime_type`, or an empty
  // id when the registry holds none.
  ExtensionId GetHandlerForMimeType(const std::string& mime_type) {
    MimeHandlerRegistry* registry = MimeHandlerRegistry::Get(profile());
    CHECK(registry);
    const std::vector<ExtensionId> handlers =
        registry->GetHandlersForMimeType(mime_type, profile());
    return handlers.empty() ? ExtensionId() : handlers.front();
  }

  // Returns the RFH identified by `MimeHandlerStreamManager` as the MIME
  // handler extension host in the active tab, or nullptr if none.
  content::RenderFrameHost* FindMimeHandlerExtensionFrame() {
    content::WebContents* web_contents = GetActiveWebContents();
    auto* manager =
        mime_handler::MimeHandlerStreamManager::FromWebContents(web_contents);
    if (!manager) {
      return nullptr;
    }
    content::RenderFrameHost* extension_frame = nullptr;
    web_contents->ForEachRenderFrameHost([&](content::RenderFrameHost* rfh) {
      if (manager->IsExtensionHost(rfh)) {
        extension_frame = rfh;
      }
    });
    return extension_frame;
  }

#if BUILDFLAG(ENABLE_PDF)
  // Waits until the active tab shows the built-in PDF viewer, at the top level
  // or in a frame, then until the PDF has loaded in it.
  testing::AssertionResult WaitForBuiltInViewer() {
    content::WebContents* web_contents = GetActiveWebContents();
    if (!base::test::RunUntil([&] {
          return pdf_extension_test_util::GetOnlyPdfPluginFrame(web_contents) !=
                 nullptr;
        })) {
      content::RenderFrameHost* handler_frame = FindMimeHandlerExtensionFrame();
      return testing::AssertionFailure()
             << "no built-in PDF viewer in " << web_contents->GetVisibleURL()
             << ", MIME handler frame: "
             << (handler_frame ? handler_frame->GetLastCommittedURL() : GURL());
    }
    content::RenderFrameHost* extension_host =
        pdf_extension_test_util::GetOnlyPdfExtensionHost(web_contents);
    if (!extension_host) {
      return testing::AssertionFailure() << "no built-in PDF viewer frame";
    }
    return pdf_extension_test_util::EnsurePDFHasLoaded(
        extension_host->GetParent());
  }
#endif  // BUILDFLAG(ENABLE_PDF)

  // Blocks `kBlockedHost` as the user does in the extensions menu.
  void BlockSiteForUser() {
    PermissionsManager* permissions_manager =
        PermissionsManager::Get(profile());
    PermissionsManagerWaiter waiter(permissions_manager);
    permissions_manager->AddUserRestrictedSite(
        url::Origin::Create(embedded_test_server()->GetURL(kBlockedHost, "/")));
    waiter.WaitForUserPermissionsSettingsChange();
  }

  // Blocks `extension` on `kBlockedHost`, as the `runtime_blocked_hosts`
  // setting of the ExtensionSettings policy does.
  void BlockSiteByPolicy(const Extension& extension) {
    URLPatternSet blocked_hosts;
    blocked_hosts.AddPattern(
        URLPattern(Extension::kValidHostPermissionSchemes,
                   base::StrCat({"*://", kBlockedHost, "/*"})));
    PermissionsManagerWaiter waiter(PermissionsManager::Get(profile()));
    PermissionsUpdater(profile()).SetPolicyHostRestrictions(
        &extension, blocked_hosts, URLPatternSet());
    waiter.WaitForExtensionPermissionsUpdate();
  }

  // Loads the test extension, navigates to `url` (a resource the handler
  // intercepts), blocks until handler.js calls `chrome.test.succeed()`, and
  // returns the extension RFH (nullptr on failure). Also verifies the
  // architectural invariant that the extension frame is a cross-origin
  // iframe of a top-level embedder frame, the scenario these tests target.
  content::RenderFrameHost* LoadHandlerAndGetExtensionFrame(const GURL& url) {
    EXPECT_TRUE(
        LoadExtension(test_data_dir_.AppendASCII("generic_mime_handler")));
    return OpenUrlAndGetExtensionFrame(url);
  }

  content::RenderFrameHost* LoadHandlerAndGetExtensionFrame() {
    return LoadHandlerAndGetExtensionFrame(
        embedded_test_server()->GetURL(kTestPdfPath));
  }

  // Does what LoadHandlerAndGetExtensionFrame(url) does, for a handler
  // extension that is already loaded.
  content::RenderFrameHost* OpenUrlAndGetExtensionFrame(const GURL& url) {
    EXPECT_TRUE(OpenTestURL(url, /*open_in_incognito=*/false));
    content::RenderFrameHost* extension_frame = FindMimeHandlerExtensionFrame();
    if (!extension_frame) {
      return nullptr;
    }
    EXPECT_FALSE(extension_frame->IsInPrimaryMainFrame());
    content::RenderFrameHost* embedder_frame = extension_frame->GetParent();
    EXPECT_TRUE(embedder_frame);
    EXPECT_TRUE(embedder_frame->IsInPrimaryMainFrame());
    EXPECT_NE(extension_frame->GetLastCommittedOrigin(),
              embedder_frame->GetLastCommittedOrigin());
    return extension_frame;
  }

  // Writes a PDF handler that runs handler.js into `extension_dir`, with
  // `extra_manifest_entry` in the manifest: exactly one `"key": value`
  // member, without a trailing comma.
  void WritePdfHandlerExtension(TestExtensionDir& extension_dir,
                                std::string_view extra_manifest_entry) {
    static constexpr char kManifestStart[] = R"({
      "name": "PDF handler",
      "version": "1.0",
      "manifest_version": 3,
      )";
    static constexpr char kManifestEnd[] = R"(,
      "mime_types_handler": {
        "application/pdf": {"handler_url": "handler.html"}
      }
    })";
    extension_dir.WriteManifest(
        base::StrCat({kManifestStart, extra_manifest_entry, kManifestEnd}));
    const base::FilePath handler_dir =
        test_data_dir_.AppendASCII(kTestExtensionDir);
    extension_dir.CopyFileTo(handler_dir.AppendASCII("handler.html"),
                             FILE_PATH_LITERAL("handler.html"));
    extension_dir.CopyFileTo(handler_dir.AppendASCII("handler.js"),
                             FILE_PATH_LITERAL("handler.js"));
  }

  // Returns the text of `url` fetched from `frame`, or the error `fetch()`
  // rejects with, as a string.
  content::EvalJsResult FetchText(content::RenderFrameHost* frame,
                                  const GURL& url) {
    return content::EvalJs(
        frame, content::JsReplace("fetch($1).then(response => response.text())"
                                  "    .catch(error => String(error))",
                                  url));
  }

  // Loads the test extension, navigates the active tab to `url` (a resource
  // the handler intercepts), and waits until handler.js reports success.
  void LoadHandlerAndNavigate(const GURL& url) {
    ASSERT_TRUE(LoadExtension(test_data_dir_.AppendASCII(kTestExtensionDir)));
    ResultCatcher catcher;
    ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), url));
    ASSERT_TRUE(catcher.GetNextResult()) << catcher.message();
  }

  // Returns whether a `fetch()` of `url` from the embedder document in the
  // active tab succeeds.
  content::EvalJsResult CanFetchFromEmbedder(const GURL& url) {
    return content::EvalJs(
        GetActiveWebContents()->GetPrimaryMainFrame(),
        content::JsReplace(
            "fetch($1, {mode: 'no-cors'}).then(() => true, () => false)", url));
  }

  // Returns the ID of the extension that handles a PDF response from `url`.
  ExtensionId GetPdfHandlerId(const GURL& url, bool embedded) {
    return PluginUtils::GetExtensionIdForMimeType(profile(), url, kPdfMimeType,
                                                  embedded);
  }

  // The bytes of the test extension's test.pdf.
  std::string test_pdf_bytes_;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Verifies that navigating to an application/pdf URL handled by a generic
// MIME handler extension loads the handler page in an OOPIF and that
// chrome.mimeHandler.getStreamInfo() returns correct stream metadata.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest, GetStreamInfo) {
  const Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII(kTestExtensionDir));
  ASSERT_TRUE(extension);

  // Verify the extension registered as a generic MIME handler.
  const MimeTypesHandler* handler = MimeTypesHandler::Get(*extension);
  ASSERT_TRUE(handler);
  ASSERT_FALSE(handler->IsPluginExtension());
  ASSERT_TRUE(handler->CanEmbedMimeType(kPdfMimeType));
  ASSERT_EQ(extension->id(), GetHandlerForMimeType(kPdfMimeType));

  // Set up ResultCatcher before navigation so it catches the extension's
  // chrome.test.succeed() call.
  ResultCatcher catcher;

  // Navigate to an application/pdf resource. The throttle should intercept
  // this and route it through the generic MIME handler's OOPIF path.
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            embedded_test_server()->GetURL(kTestPdfPath)));

  // The handler.js in the extension calls chrome.test.succeed() after
  // verifying getStreamInfo fields and fetching the stream data.
  ASSERT_TRUE(catcher.GetNextResult()) << catcher.message();
}

// A generic (third-party) MIME handler sees exactly the CORS-safelisted
// response headers fetch() would expose cross-origin, plus Content-Disposition
// and Accept-Ranges: the safelisted Content-Type / Cache-Control /
// Last-Modified stay visible, while the custom X-Auth-Token is filtered out.
// handler.js already asserts mimeType and the %PDF- body on this same
// navigation, so this test covers only the response headers.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       GetStreamInfoFiltersNonSafelistedResponseHeaders) {
  ASSERT_NO_FATAL_FAILURE(LoadHandlerAndNavigate(
      embedded_test_server()->GetURL(kHeaderProbePdfPath)));

  content::RenderFrameHost* extension_frame = FindMimeHandlerExtensionFrame();
  ASSERT_TRUE(extension_frame);

  // The browser must still hold the original response head.
  auto* manager = mime_handler::MimeHandlerStreamManager::FromWebContents(
      GetActiveWebContents());
  ASSERT_TRUE(manager);
  base::WeakPtr<StreamContainer> stream =
      manager->GetStreamContainer(extension_frame->GetParent());
  ASSERT_TRUE(stream);
  EXPECT_TRUE(
      stream->response_head()->headers->HasHeader(kAuthTokenHeaderName));
  // The stream head keeps the CSP `sandbox` that the embedder document does
  // not get, because the native fallback replays this head.
  EXPECT_EQ("sandbox", stream->response_head()->headers->GetNormalizedHeader(
                           kCspHeaderName));
  EXPECT_EQ(kPdfMimeType, stream->response_head()->mime_type);

  // Whether getStreamInfo()'s responseHeaders contains `name`
  // (case-insensitive).
  auto has_header = [&](const char* name) {
    return content::EvalJs(
        extension_frame,
        content::JsReplace(
            "chrome.mimeHandler.getStreamInfo().then(info =>"
            "  Object.keys(info.responseHeaders)"
            "    .some(k => k.toLowerCase() === $1.toLowerCase()))",
            name));
  };

  // Every CORS-safelisted response header the server sent must stay visible.
  // These positive checks are also the vacuity guard: were responseHeaders
  // ever empty or getStreamInfo() to fail, they would fail here instead of
  // letting the X-Auth-Token check below pass against an empty object.
  EXPECT_EQ(true, has_header("Content-Type"));
  EXPECT_EQ(true, has_header("Cache-Control"));
  EXPECT_EQ(true, has_header("Last-Modified"));

  // The non-safelisted header must be stripped.
  EXPECT_EQ(false, has_header("X-Auth-Token"));

  // The handler's stream fetch is restricted the same way.
  std::vector<std::string> fetch_header_names;
  for (const base::Value& name :
       content::EvalJs(extension_frame, "window.streamFetchHeaderNames")
           .ExtractList()) {
    fetch_header_names.push_back(base::ToLowerASCII(name.GetString()));
  }
  // An empty list would pass the negative checks, so look for a header first.
  EXPECT_TRUE(std::ranges::contains(fetch_header_names, "content-type"));
  EXPECT_FALSE(std::ranges::contains(fetch_header_names,
                                     base::ToLowerASCII(kAuthTokenHeaderName)));
  std::vector<std::string> disallowed;
  for (const std::string& name : fetch_header_names) {
    if (!IsResponseHeaderAllowedForHandler(name)) {
      disallowed.push_back(name);
    }
  }
  EXPECT_TRUE(disallowed.empty())
      << "stream fetch exposed " << base::JoinString(disallowed, ", ");
}

// A PDF served with a strict Content-Security-Policy must still render at
// full size. If the synthetic embedder document's inline styles were dropped,
// the handler iframe would collapse to the replaced-element default 300x150
// instead of filling the page.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       CSPDoesNotBlockEmbedderStyles) {
  // The set-header-with-file default handler serves the shared test PDF with
  // the strict CSP attached.
  const GURL csp_pdf_url(embedded_test_server()->GetURL(
      std::string("/set-header-with-file/chrome/test/data/pdf/test.pdf"
                  "?Content-Security-Policy: ") +
      kStrictCspHeader));
  content::RenderFrameHost* extension_frame =
      LoadHandlerAndGetExtensionFrame(csp_pdf_url);
  ASSERT_TRUE(extension_frame);

  // Cross-process frame geometry propagates asynchronously from the parent
  // renderer's layout; wait for it before comparing bounds.
  content::WaitForHitTestData(extension_frame);

  content::WebContents* web_contents = GetActiveWebContents();
  const gfx::Rect embedder_rect =
      web_contents->GetPrimaryMainFrame()->GetView()->GetViewBounds();
  ASSERT_FALSE(embedder_rect.IsEmpty());
  EXPECT_EQ(embedder_rect, extension_frame->GetView()->GetViewBounds());

  // The response's CSP does not apply to the embedder document. Its
  // `default-src 'none'` would block this fetch.
  EXPECT_EQ(true, CanFetchFromEmbedder(csp_pdf_url));
}

// The embedder document holds only UA-generated markup, and a response
// `sandbox` on it would block the handler.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       CSPDoesNotApplyToEmbedderDocument) {
  const GURL csp_pdf_url(embedded_test_server()->GetURL(
      "/set-header-with-file/chrome/test/data/pdf/test.pdf"
      "?Content-Security-Policy: sandbox; connect-src 'none'"
      "&Content-Security-Policy-Report-Only: connect-src 'none'"));
  ASSERT_NO_FATAL_FAILURE(LoadHandlerAndNavigate(csp_pdf_url));

  // Neither policy blocks or reports the fetch. A violation event for the
  // fetch fires before `fetch()` settles, so the list is complete here.
  EXPECT_EQ("allowed",
            content::EvalJs(GetActiveWebContents()->GetPrimaryMainFrame(),
                            content::JsReplace(R"(
      (async () => {
        const dispositions = [];
        document.addEventListener('securitypolicyviolation',
                                  e => dispositions.push(e.disposition));
        const allowed = await fetch($1).then(() => true, () => false);
        return [allowed ? 'allowed' : 'blocked', ...new Set(dispositions)]
            .join(' ');
      })())",
                                               csp_pdf_url)));
}

// The response's `frame-ancestors` still applies, so a page cannot embed a PDF
// that forbids it.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       CSPFrameAncestorsBlocksEmbeddedHandler) {
  const GURL csp_pdf_url(embedded_test_server()->GetURL(
      "/set-header-with-file/chrome/test/data/pdf/test.pdf"
      "?Content-Security-Policy: sandbox; frame-ancestors 'none'"));
  ASSERT_TRUE(LoadExtension(test_data_dir_.AppendASCII(kTestExtensionDir)));
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            embedded_test_server()->GetURL("/echo")));

  content::TestNavigationObserver observer(csp_pdf_url);
  observer.WatchExistingWebContents();
  ASSERT_TRUE(
      content::ExecJs(GetActiveWebContents(), content::JsReplace(R"(
      const frame = document.createElement('iframe');
      frame.src = $1;
      document.body.appendChild(frame);)",
                                                                 csp_pdf_url)));
  observer.Wait();
  EXPECT_EQ(net::ERR_BLOCKED_BY_RESPONSE, observer.last_net_error_code());
}

// `allow-bogus` is an invalid token, so the `sandbox` policy has a parse
// error but still applies in full. It is cleared from the embedder document
// like any other policy.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       CSPSandboxWithParseErrorDoesNotBlockHandler) {
  ASSERT_NO_FATAL_FAILURE(LoadHandlerAndNavigate(embedded_test_server()->GetURL(
      "/set-header-with-file/chrome/test/data/pdf/test.pdf"
      "?Content-Security-Policy: sandbox allow-bogus")));
}

// `Clear-Site-Data: "clientHints"` stops the response's `Accept-CH` from
// storing hints. Clearing the CSP from the embedder document must not undo
// that.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       CSPSandboxDoesNotStoreClearedClientHints) {
  const GURL csp_pdf_url(embedded_test_server()->GetURL(
      "/set-header-with-file/chrome/test/data/pdf/test.pdf"
      "?Content-Security-Policy: sandbox"
      "&Clear-Site-Data: \"clientHints\""
      "&Accept-CH: Sec-CH-UA-Model"));
  ASSERT_NO_FATAL_FAILURE(LoadHandlerAndNavigate(csp_pdf_url));

  // A later request to the same origin carries no stored hint.
  ASSERT_TRUE(NavigateToURL(
      GetActiveWebContents(),
      embedded_test_server()->GetURL("/echoheader?Sec-CH-UA-Model")));
  EXPECT_EQ("None", content::EvalJs(GetActiveWebContents(),
                                    "document.body.textContent"));
}

// A blob: PDF's synthetic embedder document inherits its CSP from the
// creator document rather than from response headers. The inherited
// style-src 'none' must not break the embedder's inline styles either.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       InheritedCSPDoesNotBlockEmbedderStyles) {
  ASSERT_TRUE(LoadExtension(test_data_dir_.AppendASCII(kTestExtensionDir)));

  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents, embedded_test_server()->GetURL(
                                              "/blob_pdf_iframe_csp.html")));

  // Open the blob PDF in an iframe and wait for both the navigation and the
  // handler's chrome.test.succeed().
  ResultCatcher catcher;
  content::TestNavigationObserver navigation_observer(web_contents);
  ASSERT_TRUE(content::ExecJs(web_contents->GetPrimaryMainFrame(),
                              "openBlobPdfInIframe()"));
  navigation_observer.Wait();
  ASSERT_TRUE(navigation_observer.last_navigation_succeeded());
  ASSERT_TRUE(catcher.GetNextResult()) << catcher.message();

  // The synthetic embedder document committed in the iframe sets margin:0
  // inline; without the exemption the inherited CSP drops it and the body
  // regains the default 8px margin.
  content::RenderFrameHost* embedder_host =
      content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(embedder_host);
  EXPECT_EQ("0px",
            content::EvalJs(
                embedder_host,
                "getComputedStyle(document.body).getPropertyValue('margin')"));
}

// Verifies that a generic MIME handler with `can_embed: false` is selected
// for top-level navigations but bypassed for embedded loads.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       EmbeddedLoadHonorsCanEmbed) {
  const GURL pdf_url = embedded_test_server()->GetURL(kTestPdfPath);
  const Extension* extension = LoadExtension(
      test_data_dir_.AppendASCII("generic_mime_handler_no_embed"));
  ASSERT_TRUE(extension);

  EXPECT_EQ(extension->id(), GetPdfHandlerId(pdf_url, /*embedded=*/false));
  EXPECT_NE(extension->id(), GetPdfHandlerId(pdf_url, /*embedded=*/true));
}

// With the handler disabled via options, the navigation-path lookup
// (PluginUtils::GetExtensionIdForMimeType) must not return the
// extension id, and the resulting page must not contain an extension
// frame owned by this handler.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       DisabledHandlerFallsBackOnNavigation) {
  const GURL pdf_url = embedded_test_server()->GetURL(kTestPdfPath);
  const Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII("generic_mime_handler"));
  ASSERT_TRUE(extension);

  // Before disable: extension is the active handler along both paths.
  auto* registry = MimeHandlerRegistry::Get(profile());
  ASSERT_TRUE(registry);
  ASSERT_EQ(extension->id(), GetHandlerForMimeType(kPdfMimeType));
  ASSERT_EQ(extension->id(), GetPdfHandlerId(pdf_url, /*embedded=*/false));

  // Disable for the PDF MIME type.
  registry->SetEnabledForMimeType(extension->id(), kPdfMimeType, false,
                                  profile());

  // Both lookup paths now skip this handler and fall through to the
  // built-in PDF extension, which is always registered for
  // application/pdf in this browsertest profile.
  EXPECT_EQ(extension_misc::kPdfExtensionId, GetHandlerForMimeType(kPdfMimeType));
  EXPECT_EQ(extension_misc::kPdfExtensionId,
            GetPdfHandlerId(pdf_url, /*embedded=*/false));

  // Navigate. The extension must NOT own any frame in the resulting page.
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents, pdf_url));

  // Walk the frame tree. No frame should be owned by the extension.
  const std::string extension_host = extension->id();
  bool found_extension_frame = false;
  web_contents->ForEachRenderFrameHost([&](content::RenderFrameHost* rfh) {
    const GURL& url = rfh->GetLastCommittedURL();
    if (url.SchemeIs(kExtensionScheme) && url.host() == extension_host) {
      found_extension_frame = true;
    }
  });
  EXPECT_FALSE(found_extension_frame);
}

// Full JS-to-navigation end-to-end: the test extension's handler.js
// calls chrome.mimeHandler.setMimeHandlerOptions({enabled:false}), then
// a subsequent navigation confirms the pref took effect through the
// navigation path.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       DisableViaApiFallsBackOnNextNavigation) {
  const GURL pdf_url = embedded_test_server()->GetURL(kTestPdfPath);
  const Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII("generic_mime_handler"));
  ASSERT_TRUE(extension);

  auto* registry = MimeHandlerRegistry::Get(profile());
  ASSERT_TRUE(registry);
  ASSERT_EQ(extension->id(), GetHandlerForMimeType(kPdfMimeType));

  // First navigation: /test.pdf?action=disable. handler.js branches
  // to calling chrome.mimeHandler.setMimeHandlerOptions and then
  // chrome.test.succeed(). Wait for ResultCatcher to observe success.
  ResultCatcher catcher;
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents, embedded_test_server()->GetURL(
                                              "/test.pdf?action=disable")));
  ASSERT_TRUE(catcher.GetNextResult()) << catcher.message();

  // JS setMimeHandlerOptions has persisted the pref. Registry now
  // reports the handler disabled for the PDF MIME type.
  EXPECT_FALSE(
      registry->IsEnabledForMimeType(extension->id(), kPdfMimeType, profile()));

  // Both lookup paths now skip this handler and fall through to the
  // built-in PDF extension, which is always registered for
  // application/pdf in this browsertest profile.
  EXPECT_EQ(extension_misc::kPdfExtensionId, GetHandlerForMimeType(kPdfMimeType));
  EXPECT_EQ(extension_misc::kPdfExtensionId,
            GetPdfHandlerId(pdf_url, /*embedded=*/false));

  // Second navigation: plain /test.pdf. The extension must NOT own any
  // frame (built-in PDF or native fallback handles the response).
  ASSERT_TRUE(NavigateToURL(web_contents, pdf_url));

  // Walk only the active (primary) frame tree. The first navigation's
  // document may still be retained in the BackForwardCache and would be
  // visited by WebContents::ForEachRenderFrameHost.
  const std::string extension_host = extension->id();
  bool found_extension_frame = false;
  web_contents->GetPrimaryMainFrame()->ForEachRenderFrameHost(
      [&](content::RenderFrameHost* rfh) {
        const GURL& url = rfh->GetLastCommittedURL();
        if (url.SchemeIs(kExtensionScheme) && url.host() == extension_host) {
          found_extension_frame = true;
        }
      });
  EXPECT_FALSE(found_extension_frame);
}

// handler.js turns embedding off through the API. Top-level loads are expected
// to stay with the extension, and a PDF in an iframe is expected to go to the
// next handler by precedence.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       DisablingEmbedViaApiKeepsOnlyTopLevelLoads) {
  const GURL pdf_url = embedded_test_server()->GetURL(kTestPdfPath);
  const Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII(kTestExtensionDir));
  ASSERT_TRUE(extension);

  ResultCatcher catcher;
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(
      web_contents,
      embedded_test_server()->GetURL("/test.pdf?action=disable-embedded")));
  ASSERT_TRUE(catcher.GetNextResult()) << catcher.message();

  EXPECT_EQ(extension->id(), GetPdfHandlerId(pdf_url, /*embedded=*/false));
  EXPECT_EQ(extension_misc::kPdfExtensionId,
            GetPdfHandlerId(pdf_url, /*embedded=*/true));

  ASSERT_TRUE(NavigateToURL(web_contents,
                            embedded_test_server()->GetURL(kIframeHostPath)));
  content::RenderFrameHost* viewer_frame = FindMimeHandlerExtensionFrame();
  ASSERT_TRUE(viewer_frame);
  EXPECT_EQ(extension_misc::kPdfExtensionId,
            viewer_frame->GetLastCommittedOrigin().host());
}

// An embedded load is expected to go to the highest-precedence handler that may
// embed, or to the built-in viewer when no handler may embed.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       EmbeddedLoadFollowsStoredCanEmbedByPrecedence) {
  const GURL pdf_url = embedded_test_server()->GetURL(kTestPdfPath);
  const Extension* backup_handler =
      LoadExtension(test_data_dir_.AppendASCII(kTestExtensionDir));
  ASSERT_TRUE(backup_handler);
  // The manifest of the preferred handler says can_embed false.
  const Extension* preferred_handler = LoadExtension(
      test_data_dir_.AppendASCII("generic_mime_handler_no_embed"));
  ASSERT_TRUE(preferred_handler);
  auto* registry = MimeHandlerRegistry::Get(profile());
  ASSERT_EQ(preferred_handler->id(), GetHandlerForMimeType(kPdfMimeType));

  {
    // Both handlers may embed. The preferred handler is expected to take
    // embedded loads.
    registry->SetCanEmbedForMimeType(preferred_handler->id(), kPdfMimeType,
                                     true, profile());
    registry->SetCanEmbedForMimeType(backup_handler->id(), kPdfMimeType, true,
                                     profile());
    EXPECT_EQ(preferred_handler->id(),
              GetPdfHandlerId(pdf_url, /*embedded=*/true));
  }

  {
    // Only the backup handler may embed. It is expected to take embedded
    // loads.
    registry->SetCanEmbedForMimeType(preferred_handler->id(), kPdfMimeType,
                                     false, profile());
    registry->SetCanEmbedForMimeType(backup_handler->id(), kPdfMimeType, true,
                                     profile());
    EXPECT_EQ(backup_handler->id(),
              GetPdfHandlerId(pdf_url, /*embedded=*/true));
  }

  {
    // Neither handler may embed. Embedded loads are expected to go to the
    // built-in viewer, and top-level loads to stay with the preferred handler.
    registry->SetCanEmbedForMimeType(preferred_handler->id(), kPdfMimeType,
                                     false, profile());
    registry->SetCanEmbedForMimeType(backup_handler->id(), kPdfMimeType, false,
                                     profile());
    EXPECT_EQ(extension_misc::kPdfExtensionId,
              GetPdfHandlerId(pdf_url, /*embedded=*/true));
    EXPECT_EQ(preferred_handler->id(),
              GetPdfHandlerId(pdf_url, /*embedded=*/false));
  }

  {
    // The preferred handler may embed but is disabled. The backup handler is
    // expected to take embedded loads.
    registry->SetCanEmbedForMimeType(preferred_handler->id(), kPdfMimeType,
                                     true, profile());
    registry->SetEnabledForMimeType(preferred_handler->id(), kPdfMimeType,
                                    false, profile());
    registry->SetCanEmbedForMimeType(backup_handler->id(), kPdfMimeType, true,
                                     profile());
    EXPECT_EQ(backup_handler->id(),
              GetPdfHandlerId(pdf_url, /*embedded=*/true));
  }
}

// When a split mode extension disables its MIME handler from an incognito tab,
// regular tabs should still open PDFs in the extension. The next incognito
// session should open PDFs in the extension again.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       SplitModeIncognitoChangeLastsForIncognitoSession) {
  const GURL pdf_url = embedded_test_server()->GetURL(kTestPdfPath);
  TestExtensionDir extension_dir;
  WritePdfHandlerExtension(extension_dir, R"("incognito": "split")");
  const Extension* extension =
      LoadExtension(extension_dir.UnpackedPath(), {.allow_in_incognito = true});
  ASSERT_TRUE(extension);

  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  Profile* incognito_profile = incognito_browser->GetProfile();
  {
    // Before any change, both profiles are expected to use the extension.
    EXPECT_EQ(extension->id(), GetPdfHandlerId(pdf_url, /*embedded=*/false));
    EXPECT_EQ(extension->id(), PluginUtils::GetExtensionIdForMimeType(
                                   incognito_profile, pdf_url, kPdfMimeType,
                                   /*embedded=*/false));
  }

  {
    // After handler.js disables the MIME handler from the incognito tab,
    // incognito PDF loads are expected to go to the built-in viewer and regular
    // PDF loads to stay with the extension. When handler.js reads the options
    // back, the registry is expected to return the value set from incognito,
    // not the value for regular tabs.
    ResultCatcher catcher;
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        incognito_browser,
        embedded_test_server()->GetURL("/test.pdf?action=disable")));
    ASSERT_TRUE(catcher.GetNextResult()) << catcher.message();
    EXPECT_EQ(extension_misc::kPdfExtensionId,
              PluginUtils::GetExtensionIdForMimeType(incognito_profile, pdf_url,
                                                     kPdfMimeType,
                                                     /*embedded=*/false));
    EXPECT_EQ(extension->id(), GetPdfHandlerId(pdf_url, /*embedded=*/false));
  }

  {
    // Closing the last incognito window ends the incognito session. The next
    // incognito session is expected to use the manifest values again.
    CloseBrowserSynchronously(incognito_browser);
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return !profile()->HasPrimaryOTRProfile(); }));
    Profile* next_incognito_profile = CreateIncognitoBrowser()->GetProfile();
    EXPECT_EQ(extension->id(), PluginUtils::GetExtensionIdForMimeType(
                                   next_incognito_profile, pdf_url,
                                   kPdfMimeType, /*embedded=*/false));
  }
}

// The "Download PDFs instead of automatically opening them in Chrome"
// preference suppresses every in-browser PDF handler, not only the
// built-in PDF viewer.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       AlwaysOpenPdfExternallySuppressesGenericHandler) {
  const GURL pdf_url = embedded_test_server()->GetURL(kTestPdfPath);
  ASSERT_TRUE(LoadExtension(test_data_dir_.AppendASCII(kTestExtensionDir)));
  profile()->GetPrefs()->SetBoolean(prefs::kPluginsAlwaysOpenPdfExternally,
                                    true);

  EXPECT_EQ(std::string(), GetPdfHandlerId(pdf_url, /*embedded=*/false));

  // The built-in viewer also registers "text/pdf", so the preference has to
  // cover that MIME type as well.
  EXPECT_EQ(std::string(), PluginUtils::GetExtensionIdForMimeType(
                               profile(), pdf_url, "text/pdf",
                               /*embedded=*/false));

  content::DownloadTestObserverTerminal download_observer(
      profile()->GetDownloadManager(), /*wait_count=*/1,
      content::DownloadTestObserver::ON_DANGEROUS_DOWNLOAD_FAIL);

  // The response is downloaded, so no navigation commits in the tab and
  // content::NavigateToURL() would report failure.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), pdf_url));

  // Assert rather than expect: if the handler still claims the response
  // there is no download and the wait below would hang until timeout.
  ASSERT_FALSE(FindMimeHandlerExtensionFrame());

  download_observer.WaitForFinished();
  EXPECT_EQ(1u, download_observer.NumDownloadsSeenInState(
                    download::DownloadItem::COMPLETE));
}

// Frame tree of a top-level viewer:
//   top-level frame: test.pdf, the page the browser generates to host the
//                    viewer
//     iframe: the viewer of `handler`, then of `next_handler`, then the
//             built-in PDF viewer (with ENABLE_PDF)
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       UninstallingHandlerHandsDocumentToNextHandler) {
  // The handler installed last takes the document. The `embeddable` fixture is
  // only a second PDF handler here.
  const Extension* next_handler = LoadExtension(
      test_data_dir_.AppendASCII(kTestExtensionDir).AppendASCII("embeddable"));
  ASSERT_TRUE(next_handler);
  const Extension* handler =
      LoadExtension(test_data_dir_.AppendASCII(kTestExtensionDir));
  ASSERT_TRUE(handler);

  // First, open a PDF and check that `handler` shows it.
  ASSERT_TRUE(OpenTestURL(embedded_test_server()->GetURL(kTestPdfPath)));
  content::RenderFrameHost* viewer_frame = FindMimeHandlerExtensionFrame();
  ASSERT_TRUE(viewer_frame);
  EXPECT_EQ(handler->id(), viewer_frame->GetLastCommittedOrigin().host());
  // Add a second tab so that the next step fails if Chrome closes the viewer's
  // tab on unload. With only one tab, Chrome would load the New Tab page in
  // that tab instead of closing it, and the reload may cancel that load.
  ASSERT_TRUE(
      AddTabAtIndex(1, GURL(url::kAboutBlankURL), ui::PAGE_TRANSITION_TYPED));
  browser()->tab_strip_model()->ActivateTabAt(0);

  // Second, uninstall `handler` and check that `next_handler` shows the
  // document in the same tab.
  UninstallExtension(handler->id());
  ASSERT_TRUE(base::test::RunUntil([&] {
    content::RenderFrameHost* next_viewer = FindMimeHandlerExtensionFrame();
    return next_viewer &&
           next_viewer->GetLastCommittedOrigin().host() == next_handler->id();
  }));

#if BUILDFLAG(ENABLE_PDF)
  // Finally, uninstall `next_handler` and check that the built-in PDF viewer
  // shows the document.
  UninstallExtension(next_handler->id());
  EXPECT_TRUE(WaitForBuiltInViewer());
#endif  // BUILDFLAG(ENABLE_PDF)
}

// A viewer with a beforeunload handler is expected to reload for the next
// handler without a prompt when its MIME handler extension is uninstalled.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       UninstallingHandlerSkipsUnsavedEditsPrompt) {
  const Extension* next_handler = LoadExtension(
      test_data_dir_.AppendASCII(kTestExtensionDir).AppendASCII("embeddable"));
  ASSERT_TRUE(next_handler);
  content::RenderFrameHost* viewer = LoadHandlerAndGetExtensionFrame();
  ASSERT_TRUE(viewer);
  const ExtensionId handler_id = viewer->GetLastCommittedOrigin().host();
  ASSERT_TRUE(content::ExecJs(
      viewer,
      "window.addEventListener('beforeunload', e => e.preventDefault());"));
  content::PrepContentsForBeforeUnloadTest(GetActiveWebContents());
  auto* dialog_queue = javascript_dialogs::AppModalDialogQueue::GetInstance();

  UninstallExtension(handler_id);

  const auto next_viewer_loaded = [&] {
    content::RenderFrameHost* next_viewer = FindMimeHandlerExtensionFrame();
    return next_viewer &&
           next_viewer->GetLastCommittedOrigin().host() == next_handler->id();
  };
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return dialog_queue->HasActiveDialog() || next_viewer_loaded(); }));
  EXPECT_FALSE(dialog_queue->HasActiveDialog());
  if (dialog_queue->HasActiveDialog()) {
    // If the prompt showed anyway, accept it so that the reload replaces the
    // viewer and the browser can close at teardown.
    dialog_queue->active_dialog()->view()->AcceptAppModalDialog();
    ASSERT_TRUE(base::test::RunUntil(next_viewer_loaded));
  }
}

#if BUILDFLAG(ENABLE_PDF)
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       UserBlockedSitePdfGoesToBuiltInViewer) {
  ASSERT_TRUE(LoadExtension(test_data_dir_.AppendASCII(kTestExtensionDir)));
  BlockSiteForUser();

  ASSERT_TRUE(NavigateToURL(
      GetActiveWebContents(),
      embedded_test_server()->GetURL(kBlockedHost, kTestPdfPath)));
  EXPECT_TRUE(WaitForBuiltInViewer());
}

IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       OtherExtensionPdfGoesToBuiltInViewer) {
  ASSERT_TRUE(LoadExtension(test_data_dir_.AppendASCII(kTestExtensionDir)));
  const Extension* other_extension =
      LoadExtension(base::PathService::CheckedGet(chrome::DIR_TEST_DATA)
                        .AppendASCII("pdf/extension_with_pdf"));
  ASSERT_TRUE(other_extension);

  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            other_extension->GetResourceURL("test.pdf")));
  EXPECT_TRUE(WaitForBuiltInViewer());
}

// A chrome-untrusted:// page shows a PDF as a blob: URL that it made, as the
// ChromeOS Files app does for Quick View. No extension may access that page.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       UntrustedPageBlobPdfGoesToBuiltInViewer) {
  static constexpr char kUntrustedHost[] = "pdf-host";
  ASSERT_TRUE(LoadExtension(test_data_dir_.AppendASCII(kTestExtensionDir)));
  content::TestUntrustedDataSourceHeaders headers;
  headers.child_src = "child-src blob:;";
  content::WebUIConfigMap::GetInstance().AddUntrustedWebUIConfig(
      std::make_unique<ui::TestUntrustedWebUIConfig>(kUntrustedHost, headers));

  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(
      web_contents, content::GetChromeUntrustedUIURL(
                        base::StrCat({kUntrustedHost, "/title1.html"}))));
  ASSERT_TRUE(content::ExecJs(
      web_contents,
      content::JsReplace(
          "const bytes = Uint8Array.from(atob($1), c => c.charCodeAt(0));"
          "const f = document.createElement('iframe');"
          "f.src = URL.createObjectURL("
          "    new Blob([bytes], {type: 'application/pdf'}));"
          "document.body.appendChild(f);",
          base::Base64Encode(test_pdf_bytes_))));
  EXPECT_TRUE(WaitForBuiltInViewer());
}

#if BUILDFLAG(IS_CHROMEOS)
// A PDF on a FileSystemProvider volume, such as OneDrive, opens as an
// externalfile: URL. No extension may access such a URL.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       ExternalFilePdfGoesToBuiltInViewer) {
  ASSERT_TRUE(LoadExtension(test_data_dir_.AppendASCII(kTestExtensionDir)));
  file_manager::test::FakeProvidedFileSystemOneDrive* file_system =
      file_manager::test::MountFakeProvidedFileSystemOneDrive(profile());
  ASSERT_TRUE(file_system);
  // The fake file system serves reads only for `kFakeFilePath`, so that file
  // holds the PDF.
  const base::FilePath pdf_path(ash::file_system_provider::kFakeFilePath);
  ash::file_system_provider::FakeEntry* entry = file_system->GetEntry(pdf_path);
  ASSERT_TRUE(entry);
  entry->contents = test_pdf_bytes_;
  *entry->metadata->size = test_pdf_bytes_.size();
  *entry->metadata->mime_type = kPdfMimeType;
  const GURL external_file_url = ash::CreateExternalFileURLFromPath(
      profile(), file_system->GetFileSystemInfo().mount_path().Append(
                     pdf_path.BaseName()));
  ASSERT_TRUE(external_file_url.SchemeIs(content::kExternalFileScheme));

  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), external_file_url));
  EXPECT_TRUE(WaitForBuiltInViewer());
}
#endif  // BUILDFLAG(IS_CHROMEOS)
#endif  // BUILDFLAG(ENABLE_PDF)

// The handler is expected to get a PDF from an allowed site even when a
// blocked page embeds it.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       EmbeddedPdfFromAllowedSiteInBlockedPageGoesToHandler) {
  ASSERT_TRUE(LoadExtension(test_data_dir_.AppendASCII(kTestExtensionDir)));
  BlockSiteForUser();
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(
      web_contents, embedded_test_server()->GetURL(kBlockedHost, "/echo")));

  ResultCatcher catcher;
  ASSERT_TRUE(content::ExecJs(
      web_contents,
      content::JsReplace(
          "const f = document.createElement('iframe');"
          "f.src = $1;"
          "document.body.appendChild(f);",
          embedded_test_server()->GetURL("a.test", kTestPdfPath))));
  EXPECT_TRUE(catcher.GetNextResult()) << catcher.message();
}

IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       BlockedSiteSkipsHandlerForTopLevelAndEmbeddedLoads) {
  const Extension* handler =
      LoadExtension(test_data_dir_.AppendASCII(kTestExtensionDir));
  ASSERT_TRUE(handler);
  const GURL pdf_url =
      embedded_test_server()->GetURL(kBlockedHost, kTestPdfPath);
  ASSERT_EQ(handler->id(), GetPdfHandlerId(pdf_url, /*embedded=*/false));
  ASSERT_EQ(handler->id(), GetPdfHandlerId(pdf_url, /*embedded=*/true));

  BlockSiteForUser();

  EXPECT_EQ(extension_misc::kPdfExtensionId,
            GetPdfHandlerId(pdf_url, /*embedded=*/false));
  EXPECT_EQ(extension_misc::kPdfExtensionId,
            GetPdfHandlerId(pdf_url, /*embedded=*/true));
}

// A policy block applies to one extension, so the next handler by precedence
// is expected to take the PDF.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       PolicyBlockedHandlerHandsPdfToNextPublicHandler) {
  const Extension* next_handler = LoadExtension(
      test_data_dir_.AppendASCII(kTestExtensionDir).AppendASCII("embeddable"));
  ASSERT_TRUE(next_handler);
  const Extension* handler =
      LoadExtension(test_data_dir_.AppendASCII(kTestExtensionDir));
  ASSERT_TRUE(handler);
  const GURL pdf_url =
      embedded_test_server()->GetURL(kBlockedHost, kTestPdfPath);
  ASSERT_EQ(handler->id(), GetPdfHandlerId(pdf_url, /*embedded=*/false));

  BlockSiteByPolicy(*handler);

  EXPECT_EQ(next_handler->id(), GetPdfHandlerId(pdf_url, /*embedded=*/false));
}

// The built-in PDF viewer is a `kComponent` extension and passes
// `CanReceiveMimeHandlerResponse()` anyway, so this uses an allowlisted handler
// that is not `kComponent`.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       AllowlistedHandlerIgnoresHostBlocks) {
  static constexpr char kCsvMimeType[] = "text/csv";
  const Extension* handler =
      LoadExtension(test_data_dir_.AppendASCII("mime_handler_view"));
  ASSERT_TRUE(handler);
  ASSERT_EQ(extension_misc::kMimeHandlerPrivateTestExtensionId, handler->id());
  const GURL csv_url =
      embedded_test_server()->GetURL(kBlockedHost, "/data.csv");
  ASSERT_EQ(handler->id(),
            PluginUtils::GetExtensionIdForMimeType(
                profile(), csv_url, kCsvMimeType, /*embedded=*/false));

  BlockSiteByPolicy(*handler);

  EXPECT_EQ(handler->id(),
            PluginUtils::GetExtensionIdForMimeType(
                profile(), csv_url, kCsvMimeType, /*embedded=*/false));
}

// Verifies that every permissions policy feature is enabled on the
// MIME handler extension's outermost frame, restoring the
// top-level-frame parity these extensions had before being embedded
// as cross-origin iframes.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       AllPermissionsPolicyFeaturesEnabledInExtensionFrame) {
  content::RenderFrameHost* extension_frame = LoadHandlerAndGetExtensionFrame();
  ASSERT_TRUE(extension_frame);

  // EXPECT (not ASSERT) so a single missing feature surfaces all gaps.
  for (const auto& [feature, _] : network::GetPermissionsPolicyFeatureList(
           extension_frame->GetLastCommittedOrigin())) {
    SCOPED_TRACE(testing::Message()
                 << "feature index: " << static_cast<int>(feature));
    EXPECT_TRUE(extension_frame->IsFeatureEnabled(feature));
  }
}

// Verifies that the MIME handler extension frame can delegate
// permissions policy features to a cross-origin child iframe via the
// `allow` attribute.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       FeatureDelegatedToCrossOriginChildFrame) {
  content::RenderFrameHost* extension_frame = LoadHandlerAndGetExtensionFrame();
  ASSERT_TRUE(extension_frame);

  // `local-fonts` is EnableForSelf-by-default; without delegation a
  // cross-origin child would not receive it.
  GURL child_url = embedded_test_server()->GetURL("cdn.example", "/echo");
  content::TestNavigationObserver iframe_observer(GetActiveWebContents());
  ASSERT_TRUE(content::ExecJs(
      extension_frame,
      content::JsReplace("const f = document.createElement('iframe');"
                         "f.allow = 'local-fonts';"
                         "f.src = $1;"
                         "document.body.appendChild(f);",
                         child_url)));
  iframe_observer.Wait();

  content::RenderFrameHost* child_frame =
      content::ChildFrameAt(extension_frame, 0);
  ASSERT_TRUE(child_frame);
  EXPECT_TRUE(child_frame->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kLocalFonts));
}

// Verifies that a user permission granted to the embedder origin does
// NOT leak to the MIME handler extension frame. The override opens the
// permissions-policy gate for every feature on the extension frame, but
// permissions-policy is only a gate -- the actual permission check is
// keyed on the calling document's origin. The extension frame's origin
// remains `chrome-extension://<ID>/`, so a grant scoped to the embedder
// origin must read as `prompt` (i.e., not granted) when queried from
// the extension.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       EmbedderPermissionGrantDoesNotLeakToExtensionFrame) {
  // Grant geolocation to the embedder origin before navigation.
  // Geolocation is `EnableForSelf` in permissions-policy AND gated by a
  // per-origin user grant, which makes it the right discriminator: if
  // the override accidentally laundered permissions across origins, the
  // extension frame would read `granted` here.
  GURL embedder_url = embedded_test_server()->GetURL("/test.pdf");
  HostContentSettingsMapFactory::GetForProfile(profile())
      ->SetContentSettingDefaultScope(embedder_url, embedder_url,
                                      ContentSettingsType::GEOLOCATION,
                                      CONTENT_SETTING_ALLOW);

  content::RenderFrameHost* extension_frame = LoadHandlerAndGetExtensionFrame();
  ASSERT_TRUE(extension_frame);
  content::RenderFrameHost* embedder_frame = extension_frame->GetParent();
  ASSERT_TRUE(embedder_frame);

  // Sanity: the permissions-policy gate is open in the extension frame.
  // If this fails, a `prompt` result below would be a false positive --
  // the gate, not the grant, would be blocking access.
  ASSERT_TRUE(extension_frame->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kGeolocation));

  constexpr char kQueryGeolocation[] =
      "navigator.permissions.query({name: 'geolocation'})"
      "    .then(status => status.state)";

  // The embedder grant resolves against the embedder origin.
  EXPECT_EQ("granted", content::EvalJs(embedder_frame, kQueryGeolocation));

  // From the extension frame the grant must not appear. A regression to
  // `granted` would mean the override is laundering host-page
  // permissions to the extension origin.
  EXPECT_EQ("prompt", content::EvalJs(extension_frame, kQueryGeolocation));
}

// The page around a generic handler is not expected to take the background
// color of the built-in PDF viewer, which handles the same MIME type.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       EmbedderPageHasNoBuiltInPdfBackgroundColor) {
  ASSERT_TRUE(LoadHandlerAndGetExtensionFrame());

  EXPECT_EQ("", content::EvalJs(GetActiveWebContents(),
                                "document.body.style.backgroundColor"));
}

// TODO(crbug.com/592580349): Enable when `ENABLE_PDF` is false.
#if BUILDFLAG(ENABLE_PDF)
// Verifies that after a generic MIME handler loads, its extension frame cannot
// navigate to about:blank.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       AboutBlankNavigationBlockedInExtensionFrame) {
  content::RenderFrameHost* extension_frame = LoadHandlerAndGetExtensionFrame();
  ASSERT_TRUE(extension_frame);

  const GURL expected_url = extension_frame->GetLastCommittedURL();
  const GURL about_blank_url(url::kAboutBlankURL);
  content::TestNavigationManager nav_manager(GetActiveWebContents(),
                                             about_blank_url);
  ASSERT_TRUE(content::ExecJs(
      extension_frame, content::JsReplace("location = $1", about_blank_url)));
  ASSERT_TRUE(nav_manager.WaitForNavigationFinished());
  ASSERT_FALSE(nav_manager.was_committed());
  EXPECT_EQ(expected_url, extension_frame->GetLastCommittedURL());
}
#endif  // BUILDFLAG(ENABLE_PDF)

// A PDF links to content on another host. Its handler's stream holds only the
// PDF bytes. Like any extension page, the handler needs a host permission to
// fetch the linked content or the PDF's own URL.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       HandlerNeedsHostPermissionToFetchReferencedContent) {
  TestExtensionDir extension_dir;
  WritePdfHandlerExtension(
      extension_dir,
      R"("optional_host_permissions": ["http://a.test/*", "http://b.test/*"])");
  const Extension* extension = LoadExtension(extension_dir.UnpackedPath());
  ASSERT_TRUE(extension);

  const GURL pdf_url =
      embedded_test_server()->GetURL("a.test", kReferencingPdfPath);
  const GURL referenced_url =
      embedded_test_server()->GetURL(kReferencedHost, kReferencedPath);
  content::RenderFrameHost* extension_frame =
      OpenUrlAndGetExtensionFrame(pdf_url);
  ASSERT_TRUE(extension_frame);

  const std::string pdf_body = BuildPdfReferencing(referenced_url);
  EXPECT_EQ(pdf_body, content::EvalJs(extension_frame, kStreamTextScript));
  EXPECT_EQ(kFetchBlockedError, FetchText(extension_frame, referenced_url));
  EXPECT_EQ(kFetchBlockedError, FetchText(extension_frame, pdf_url));

  permissions_test_util::GrantOptionalPermissionsAndWaitForCompletion(
      profile(), *extension,
      PermissionsParser::GetOptionalPermissions(extension));

  EXPECT_EQ("Echo", FetchText(extension_frame, referenced_url));
  EXPECT_EQ(pdf_body, FetchText(extension_frame, pdf_url));
}

// A local PDF the user opens reaches its handler without "Allow access to file
// URLs", and the stream holds only that PDF. The user picked the handler for
// PDFs, so the opened file counts as a file explicitly shared with the
// extension, see "An extension is able to read file contents from the local
// machine" in //extensions/docs/security_faq.md.
// That setting still gates every other local file. Without it, the handler
// cannot fetch a file the PDF links to or the PDF's own URL, even with the
// `file:///*` host permission.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       HandlerNeedsFileAccessToFetchReferencedLocalFile) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const LocalReferencingPdf files =
      WriteLocalReferencingPdf(temp_dir.GetPath());

  TestExtensionDir extension_dir;
  WritePdfHandlerExtension(extension_dir,
                           R"("host_permissions": ["file:///*"])");
  ASSERT_TRUE(LoadExtension(extension_dir.UnpackedPath()));
  content::RenderFrameHost* extension_frame =
      OpenUrlAndGetExtensionFrame(files.pdf_url);
  ASSERT_TRUE(extension_frame);
  EXPECT_EQ(files.pdf_body,
            content::EvalJs(extension_frame, kStreamTextScript));
  EXPECT_EQ(kFetchBlockedError,
            FetchText(extension_frame, files.referenced_url));
  EXPECT_EQ(kFetchBlockedError, FetchText(extension_frame, files.pdf_url));
}

// With "Allow access to file URLs", the handler of a local PDF can fetch the
// file the PDF links to and the PDF's own URL.
IN_PROC_BROWSER_TEST_F(GenericMimeHandlerBrowserTest,
                       HandlerWithFileAccessFetchesReferencedLocalFile) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const LocalReferencingPdf files =
      WriteLocalReferencingPdf(temp_dir.GetPath());

  TestExtensionDir extension_dir;
  WritePdfHandlerExtension(extension_dir,
                           R"("host_permissions": ["file:///*"])");
  ASSERT_TRUE(
      LoadExtension(extension_dir.UnpackedPath(), {.allow_file_access = true}));
  content::RenderFrameHost* extension_frame =
      OpenUrlAndGetExtensionFrame(files.pdf_url);
  ASSERT_TRUE(extension_frame);
  EXPECT_EQ(kReferencedFileContent,
            FetchText(extension_frame, files.referenced_url));
  EXPECT_EQ(files.pdf_body, FetchText(extension_frame, files.pdf_url));
}

}  // namespace extensions
