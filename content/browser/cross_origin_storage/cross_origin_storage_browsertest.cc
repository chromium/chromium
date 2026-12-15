// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "content/browser/blob_storage/chrome_blob_storage_context.h"
#include "content/browser/browsing_data/browsing_data_browsertest_utils.h"
#include "content/browser/cross_origin_storage/cross_origin_storage_file_handle_impl.h"
#include "content/browser/file_system_access/file_system_access_manager_impl.h"
#include "content/browser/storage_partition_impl.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/network_service_util.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/shell/browser/shell.h"
#include "net/base/url_util.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_error.mojom.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_file_writer.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content {

namespace {

// Cross-Origin Storage is exposed only to secure contexts, so these tests run
// against an HTTPS server. CERT_TEST_NAMES covers a.test, b.test and c.test,
// which stand in for unrelated sites sharing the cache.
constexpr char kOriginA[] = "a.test";
constexpr char kOriginB[] = "b.test";
constexpr char kOriginC[] = "c.test";

// Digests below were produced with:
//   printf '%s' '<content>' | sha256sum
constexpr char kContent[] = "Hello, Cross-Origin Storage!";
constexpr char kContentDigest[] =
    "45f1abd8700c5686f77e47b184502dd40cf9752ef7c575d045ba87cd9a508a26";

constexpr char kSharedContent[] = "shared with any origin";
constexpr char kSharedContentDigest[] =
    "fb216316dfb9233f64423eabb1ace6134b77c044766789b365f7b2355454755a";

// Digest for empty content (""), computed with:
//   printf '' | sha256sum
constexpr char kEmptyContentDigest[] =
    "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";

// Intentionally does not hash to `kContentDigest`.
constexpr char kMismatchedContent[] = "mismatched bytes";

constexpr char kPolicyNotAllowedError[] =
    "NotAllowedError:Failed to execute 'getFileHandle' on "
    "'CrossOriginStorageManager': Cross-Origin Storage is not allowed by "
    "Permissions Policy.";
constexpr char kOpaqueNotAllowedError[] =
    "NotAllowedError:Failed to execute 'getFileHandle' on "
    "'CrossOriginStorageManager': Cross-Origin Storage is not available in "
    "opaque origins.";

// Invalid arguments script used to verify Permissions Policy / opaque-origin
// checks run before argument validation (`TypeError`).
constexpr char kInvalidArgsScript[] = R"(
  (async () => {
    try {
      await navigator.crossOriginStorage.getFileHandle(
          {algorithm: 'SHA-1', value: 'invalid'},
          {create: true, origins: 'http://insecure.test'});
      return 'unexpected_success';
    } catch (e) {
      return e.name;
    }
  })()
)";

// Returns script that creates a writable file handle for `digest`, writes
// `content`, and closes the stream, resolving to "ok" or to the rejection
// name (or `<name>:<message>` when `include_error_message` is true).
std::string WriteContentScript(const std::string& content,
                               const std::string& digest,
                               const std::string& origins_literal,
                               bool include_error_message = false) {
  return base::StrCat(
      {R"(
    (async () => {
      try {
        const handle = await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: ')",
       digest, R"('},
            {create: true, origins: )",
       origins_literal, R"(});
        const writable = await handle.createWritable();
        await writable.write(')",
       content, R"(');
        await writable.close();
        return 'ok';
      } catch (e) {
        return )",
       include_error_message ? "`${e.name}:${e.message}`" : "e.name",
       R"(;
      }
    })()
  )"});
}

// Returns script that requests a read handle for `digest` and resolves to
// "ok" or to the name of the rejection.
std::string RequestReadHandleScript(const std::string& digest) {
  return base::StrCat({R"(
    (async () => {
      try {
        await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: ')",
                       digest, R"('});
        return 'ok';
      } catch (e) {
        return e.name;
      }
    })()
  )"});
}

// Returns script that reads `digest` back via `getFileHandle` + `getFile()`
// and resolves to its text, or to the rejection name (or `<name>:<message>`
// when `include_error_message` is true).
std::string RequestFileTextScript(const std::string& digest,
                                  bool include_error_message = false) {
  return base::StrCat(
      {R"(
    (async () => {
      try {
        const handle = await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: ')",
       digest, R"('});
        const file = await handle.getFile();
        return await file.text();
      } catch (e) {
        return )",
       include_error_message ? "`${e.name}:${e.message}`" : "e.name",
       R"(;
      }
    })()
  )"});
}

// Returns script that creates a `SharedWorker` with `script_url_expr` (a JS
// expression evaluating to the URL) and `options_js`, posts `action`, and
// resolves to the worker's response, `'worker_error'`, or `'ctor:' + err.name`.
std::string RunSharedWorkerUrlExprScript(std::string_view script_url_expr,
                                         std::string_view options_js,
                                         std::string_view action = "write") {
  return base::StrCat({R"(
    (async () => {
      try {
        const worker = new SharedWorker()",
                       script_url_expr, ", ", options_js, R"();
        return await new Promise((resolve) => {
          worker.port.onmessage = (e) => resolve(e.data);
          worker.onerror = () => resolve('worker_error');
          worker.port.start();
          worker.port.postMessage(')",
                       action, R"(');
        });
      } catch (err) {
        return 'ctor:' + err.name;
      }
    })()
  )"});
}

// Returns script that creates a `SharedWorker` for `script_url` with
// `options_js` and posts `action` ('write', 'read', or 'invalid').
std::string RunSharedWorkerScript(
    std::string_view options_js,
    std::string_view script_url = "/cos_shared_worker.js",
    std::string_view action = "write") {
  return RunSharedWorkerUrlExprScript(base::StrCat({"'", script_url, "'"}),
                                      options_js, action);
}

// Returns script that creates a `DedicatedWorker` with `script_url_expr` (a JS
// expression evaluating to the URL) and `options_js`, posts `action`, and
// resolves to the worker's response, `'worker_error'` (non-`ErrorEvent` error
// such as script-start failure), `'worker_runtime_error:' + event.message`
// (uncaught worker runtime `ErrorEvent`), or `'ctor:' + err.name`.
std::string RunDedicatedWorkerUrlExprScript(std::string_view script_url_expr,
                                            std::string_view options_js = "{}",
                                            std::string_view action = "write") {
  return base::StrCat({R"(
    (async () => {
      try {
        const worker = new Worker()",
                       script_url_expr, ", ", options_js, R"();
        return await new Promise((resolve) => {
          worker.onmessage = (e) => {
            worker.terminate();
            resolve(e.data);
          };
          worker.onerror = (event) => {
            worker.terminate();
            resolve(event instanceof ErrorEvent
                        ? 'worker_runtime_error:' + event.message
                        : 'worker_error');
          };
          worker.postMessage(')",
                       action, R"(');
        });
      } catch (err) {
        return 'ctor:' + err.name;
      }
    })()
  )"});
}

struct DedicatedWorkerScriptOptions {
  std::string_view script_url = "/cos_dedicated_worker.js";
  std::string_view options_js = "{}";
  std::string_view action = "write";
};

// Returns script that creates a `DedicatedWorker` for `options.script_url` with
// `options.options_js` and posts `options.action` ('write', 'read', or
// 'invalid').
std::string RunDedicatedWorkerScript(
    DedicatedWorkerScriptOptions options = {}) {
  return RunDedicatedWorkerUrlExprScript(
      base::StrCat({"'", options.script_url, "'"}), options.options_js,
      options.action);
}

}  // namespace

class CrossOriginStorageBrowserTest : public ContentBrowserTest {
 public:
  explicit CrossOriginStorageBrowserTest(
      std::vector<base::test::FeatureRef> enabled_features =
          {blink::features::kCrossOriginStorage},
      std::vector<base::test::FeatureRef> disabled_features = {
          blink::features::kPermissionsPolicyForDedicatedWorkers,
          blink::features::kPermissionsPolicyForSharedWorkers}) {
    scoped_feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ContentBrowserTest::SetUpCommandLine(command_line);
    browsing_data_browsertest_utils::SetIgnoreCertificateErrors(command_line);
  }

  void SetUpOnMainThread() override {
    ContentBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");

    if (IsOutOfProcessNetworkService()) {
      browsing_data_browsertest_utils::SetUpMockCertVerifier(net::OK);
    }

    https_server_ = std::make_unique<net::EmbeddedTestServer>(
        net::EmbeddedTestServer::TYPE_HTTPS);
    https_server_->SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
    https_server_->RegisterRequestHandler(base::BindRepeating(
        &CrossOriginStorageBrowserTest::HandleRequest, base::Unretained(this)));
    https_server_->AddDefaultHandlers(GetTestDataFilePath());
    ASSERT_TRUE(https_server_->Start());
  }

 protected:
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) {
    if (base::StartsWith(request.relative_url, "/empty_with_cos_header.html")) {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->set_content("<!DOCTYPE html><html><body></body></html>");
      std::string header_val;
      if (net::GetValueForKeyInQuery(request.GetURL(), "allow_origin",
                                     &header_val)) {
        response->AddCustomHeader("Cross-Origin-Storage-Allow-Origin",
                                  header_val);
      }
      return response;
    }
    if (request.relative_url == "/cos_shared_worker_ceiling.js") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/javascript");
      response->set_content(R"(
        self.onconnect = (e) => {
          const port = e.ports[0];
          port.onmessage = async (msg) => {
            if (msg.data.type === 'ping') {
              port.postMessage('pong');
              return;
            }
            const { digest, content, origins } = msg.data;
            try {
              const handle = await navigator.crossOriginStorage.getFileHandle(
                  {algorithm: 'SHA-256', value: digest},
                  {create: true, origins: origins});
              const writable = await handle.createWritable();
              await writable.write(content);
              await writable.close();
              port.postMessage('ok');
            } catch (err) {
              port.postMessage(err.name);
            }
          };
        };
      )");
      return response;
    }
    if (request.relative_url == "/cos_child_worker.js") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/javascript");
      response->set_content(R"(
        self.onmessage = async (e) => {
          const { digest, content, origins } = e.data;
          try {
            const handle = await navigator.crossOriginStorage.getFileHandle(
                {algorithm: 'SHA-256', value: digest},
                {create: true, origins: origins});
            const writable = await handle.createWritable();
            await writable.write(content);
            await writable.close();
            self.postMessage('ok');
          } catch (err) {
            self.postMessage(err.name);
          }
        };
      )");
      return response;
    }
    if (request.relative_url == "/permissions_policy_disallowed.html" ||
        request.relative_url == "/permissions_policy_report_only.html" ||
        request.relative_url == "/permissions_policy_self.html") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      std::string policy_value = "cross-origin-storage=()";
      if (request.relative_url == "/permissions_policy_self.html") {
        policy_value = "cross-origin-storage=(self)";
      }
      response->AddCustomHeader(
          request.relative_url == "/permissions_policy_report_only.html"
              ? "Permissions-Policy-Report-Only"
              : "Permissions-Policy",
          policy_value);
      response->set_content("<!DOCTYPE html><html><body></body></html>");
      return response;
    }
    if (request.relative_url == "/cos_shared_worker.js" ||
        request.relative_url == "/cos_shared_worker_disallowed.js" ||
        request.relative_url == "/cos_shared_worker_wildcard_header.js" ||
        request.relative_url == "/cos_shared_worker_toplevel.js" ||
        request.relative_url == "/cos_shared_worker_toplevel_disallowed.js" ||
        request.relative_url == "/cos_dedicated_worker.js" ||
        request.relative_url == "/cos_dedicated_worker_disallowed.js" ||
        request.relative_url == "/cos_dedicated_worker_wildcard_header.js" ||
        request.relative_url == "/cos_dedicated_worker_toplevel.js" ||
        request.relative_url ==
            "/cos_dedicated_worker_toplevel_disallowed.js") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/javascript");
      if (request.relative_url.ends_with("_disallowed.js")) {
        response->AddCustomHeader("Permissions-Policy",
                                  "cross-origin-storage=()");
      } else if (request.relative_url.ends_with("_wildcard_header.js")) {
        response->AddCustomHeader("Permissions-Policy",
                                  "cross-origin-storage=*");
      }
      const bool is_dedicated =
          request.relative_url.starts_with("/cos_dedicated_worker");
      const bool is_toplevel =
          request.relative_url.starts_with("/cos_shared_worker_toplevel") ||
          request.relative_url.starts_with("/cos_dedicated_worker_toplevel");
      const std::string helpers = base::StrCat({R"(
        async function performWrite() {
          try {
            const handle = await navigator.crossOriginStorage.getFileHandle(
                {algorithm: 'SHA-256', value: ')",
                                                kSharedContentDigest, R"('},
                {create: true, origins: '*'});
            const writable = await handle.createWritable();
            await writable.write(')",
                                                kSharedContent, R"(');
            await writable.close();
            return 'ok';
          } catch (err) {
            return err.name;
          }
        }
        async function performRead() {
          try {
            const handle = await navigator.crossOriginStorage.getFileHandle(
                {algorithm: 'SHA-256', value: ')",
                                                kSharedContentDigest, R"('});
            const file = await handle.getFile();
            return await file.text();
          } catch (err) {
            return err.name;
          }
        }
        async function performInvalid() {
          try {
            await navigator.crossOriginStorage.getFileHandle(
                {algorithm: 'SHA-1', value: 'invalid'},
                {create: true, origins: 'http://insecure.test'});
            return 'unexpected_success';
          } catch (err) {
            return err.name;
          }
        }
      )"});
      if (is_dedicated && is_toplevel) {
        response->set_content(base::StrCat({helpers, R"(
          const topLevelResult = performWrite();
          self.onmessage = async () => {
            self.postMessage(await topLevelResult);
          };
        )"}));
      } else if (is_dedicated) {
        response->set_content(base::StrCat({helpers, R"(
          self.onmessage = async (msg) => {
            if (msg.data === 'read') {
              self.postMessage(await performRead());
            } else if (msg.data === 'invalid') {
              self.postMessage(await performInvalid());
            } else {
              self.postMessage(await performWrite());
            }
          };
        )"}));
      } else if (is_toplevel) {
        response->set_content(base::StrCat({helpers, R"(
          const topLevelResult = performWrite();
          self.onconnect = (event) => {
            const port = event.ports[0];
            port.onmessage = async () => {
              port.postMessage(await topLevelResult);
            };
          };
        )"}));
      } else {
        response->set_content(base::StrCat({helpers, R"(
          self.onconnect = (event) => {
            const port = event.ports[0];
            port.onmessage = async (msg) => {
              if (msg.data === 'read') {
                port.postMessage(await performRead());
              } else if (msg.data === 'invalid') {
                port.postMessage(await performInvalid());
              } else {
                port.postMessage(await performWrite());
              }
            };
          };
        )"}));
      }
      return response;
    }
    if (request.relative_url == "/cos_dedicated_worker_nested_launcher.js" ||
        request.relative_url ==
            "/cos_dedicated_worker_nested_launcher_disallowed.js") {
      std::unique_ptr<net::test_server::BasicHttpResponse> response =
          std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/javascript");
      if (request.relative_url.ends_with("_disallowed.js")) {
        response->AddCustomHeader("Permissions-Policy",
                                  "cross-origin-storage=()");
      }
      response->set_content(R"(
        self.onmessage = (e) => {
          const { innerUrl, innerOptions, action } = e.data;
          try {
            const inner = new Worker(innerUrl, innerOptions);
            inner.onmessage = (msg) => {
              inner.terminate();
              self.postMessage(msg.data);
            };
            inner.onerror = (event) => {
              inner.terminate();
              self.postMessage(event instanceof ErrorEvent
                                   ? 'inner_runtime_error:' + event.message
                                   : 'inner_worker_error');
            };
            inner.postMessage(action || 'read');
          } catch (err) {
            self.postMessage('inner_ctor:' + err.name);
          }
        };
      )");
      return response;
    }
    if (request.relative_url != "/cos_service_worker.js") {
      return nullptr;
    }
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_OK);
    response->set_content_type("text/javascript");
    response->set_content(base::StrCat({R"(
      self.onmessage = async (e) => {
        const port = e.ports[0];
        // 1. Valid write request rejects with NotAllowedError.
        try {
          await navigator.crossOriginStorage.getFileHandle(
              {algorithm: 'SHA-256', value: ')",
                                        kSharedContentDigest, R"('},
              {create: true, origins: '*'});
          port.postMessage('unexpected_write_success');
          return;
        } catch (err) {
          if (err.name !== 'NotAllowedError') {
            port.postMessage(`unexpected_write_error:${err.name}`);
            return;
          }
        }
        // 2. Valid read request rejects with NotAllowedError.
        try {
          await navigator.crossOriginStorage.getFileHandle(
              {algorithm: 'SHA-256', value: ')",
                                        kSharedContentDigest, R"('});
          port.postMessage('unexpected_read_success');
          return;
        } catch (err) {
          if (err.name !== 'NotAllowedError') {
            port.postMessage(`unexpected_read_error:${err.name}`);
            return;
          }
        }
        // 3. A request with invalid hash/origins still rejects with
        // NotAllowedError rather than TypeError because we are in a service
        // worker.
        try {
          await navigator.crossOriginStorage.getFileHandle(
              {algorithm: 'SHA-1', value: 'invalid'},
              {create: true, origins: 'http://insecure.test'});
          port.postMessage('unexpected_invalid_success');
        } catch (err) {
          port.postMessage(err.name);
        }
      };
    )"}));
    return response;
  }

  net::EmbeddedTestServer* https_server() { return https_server_.get(); }

  // Navigates to an empty page on `host` so that script can run there.
  void NavigateToHost(const std::string& host) {
    ASSERT_TRUE(
        NavigateToURL(shell(), https_server()->GetURL(host, "/empty.html")));
  }

  // Navigates to a page on `host` serving `Cross-Origin-Storage-Allow-Origin`.
  void NavigateToHostWithAllowOrigin(const std::string& host,
                                     const std::string& allow_origin,
                                     Shell* target_shell = nullptr) {
    ASSERT_TRUE(NavigateToURL(
        target_shell ? target_shell : shell(),
        https_server()->GetURL(
            host, base::StrCat({"/empty_with_cos_header.html?allow_origin=",
                                base::EscapeQueryParamValue(
                                    allow_origin, /*use_plus=*/false)}))));
  }

  base::FilePath RootDirectory() {
    return shell()->web_contents()->GetBrowserContext()->GetPath().Append(
        FILE_PATH_LITERAL("CrossOriginStorage"));
  }

  base::FilePath BlobPath(const std::string& digest) {
    return RootDirectory()
        .Append(FILE_PATH_LITERAL("blobs"))
        .AppendASCII("sha256")
        .AppendASCII(digest);
  }

  bool BlobExistsOnDisk(const std::string& digest) {
    base::ScopedAllowBlockingForTesting allow_blocking;
    return base::PathExists(BlobPath(digest));
  }

  // Nothing may be left behind in staging once an operation has finished;
  // staged files are unverified and must never become readable. Uses
  // `base::test::RunUntil` because `FileSystemUnderlyingSink::abort()` resets
  // its Mojo remote and resolves the JS promise before the browser receives the
  // pipe disconnect and finishes deleting the staging file on the background
  // sequence.
  bool StagingIsEmpty() {
    return base::test::RunUntil([this]() {
      base::ScopedAllowBlockingForTesting allow_blocking;
      return base::IsDirectoryEmpty(
          RootDirectory().Append(FILE_PATH_LITERAL("staging")));
    });
  }

  base::WeakPtr<FileSystemAccessManagerImpl> file_system_access_manager() {
    auto* storage_partition =
        static_cast<StoragePartitionImpl*>(shell()
                                               ->web_contents()
                                               ->GetBrowserContext()
                                               ->GetDefaultStoragePartition());
    return storage_partition->GetFileSystemAccessManager()->AsWeakPtr();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<net::EmbeddedTestServer> https_server_;
};

class CrossOriginStorageSharedWorkerPermissionsPolicyBrowserTest
    : public CrossOriginStorageBrowserTest {
 public:
  CrossOriginStorageSharedWorkerPermissionsPolicyBrowserTest()
      : CrossOriginStorageBrowserTest(
            /*enabled_features=*/{blink::features::kCrossOriginStorage,
                                  blink::features::
                                      kPermissionsPolicyForSharedWorkers},
            /*disabled_features=*/{}) {}
};

class CrossOriginStorageDedicatedWorkerPermissionsPolicyBrowserTest
    : public CrossOriginStorageBrowserTest {
 public:
  CrossOriginStorageDedicatedWorkerPermissionsPolicyBrowserTest()
      : CrossOriginStorageBrowserTest(
            /*enabled_features=*/{blink::features::kCrossOriginStorage,
                                  blink::features::
                                      kPermissionsPolicyForDedicatedWorkers},
            /*disabled_features=*/{}) {}

 protected:
  static constexpr char kDelegationConsoleErrorPattern[] =
      "Permissions-Policy feature 'cross-origin-storage' specified in the "
      "'allow' option cannot be delegated by the creating context to the "
      "worker script's origin.";

  EvalJsResult RunNestedDedicatedWorker(std::string_view outer_url,
                                        std::string_view outer_options,
                                        std::string_view inner_url,
                                        std::string_view inner_options,
                                        std::string_view action = "read",
                                        bool defer_outer_terminate = false) {
    const std::string_view onmessage_cleanup =
        defer_outer_terminate ? "window.__pendingOuterWorker = outer;"
                              : "outer.terminate();";
    return EvalJs(shell(), base::StrCat({R"(
      (async () => {
        const outer = new Worker(')",
                                         outer_url, "', ", outer_options, R"();
        return await new Promise((resolve) => {
          outer.onmessage = (e) => {
            )",
                                         onmessage_cleanup, R"(
            resolve(e.data);
          };
          outer.onerror = (event) => {
            outer.terminate();
            resolve(event instanceof ErrorEvent
                        ? 'outer_runtime_error:' + event.message
                        : 'outer_worker_error');
          };
          outer.postMessage({innerUrl: ')",
                                         inner_url, R"(', innerOptions: )",
                                         inner_options, ", action: '", action,
                                         R"('});
        });
      })()
    )"}));
  }

  // Runs `script` in `adapter` and verifies that `WorkerOptions.allow`
  // delegation fails with both a non-`ErrorEvent` `'worker_error'` and the
  // `AbstractWorker::ParsePermissionsPolicy()` console error.
  void ExpectDedicatedWorkerDelegationError(const ToRenderFrameHost& adapter,
                                            std::string_view script) {
    WebContentsConsoleObserver console_observer(shell()->web_contents());
    console_observer.SetPattern(kDelegationConsoleErrorPattern);
    EXPECT_EQ("worker_error", EvalJs(adapter, script));
    ASSERT_TRUE(console_observer.Wait());
    ASSERT_EQ(1u, console_observer.messages().size());
    EXPECT_EQ(blink::mojom::ConsoleMessageLevel::kError,
              console_observer.messages()[0].log_level);
  }

  // Runs a nested worker and verifies that inner `WorkerOptions.allow`
  // delegation fails with `'inner_worker_error'` and the
  // `AbstractWorker::ParsePermissionsPolicy()` console error. Defers
  // terminating the outer worker until `console_observer.Wait()` finishes so
  // `ThreadedMessagingProxyBase::ReportConsoleMessage()` cannot race with
  // `outer.terminate()`.
  void ExpectNestedDedicatedWorkerDelegationError(
      std::string_view outer_url,
      std::string_view outer_options,
      std::string_view inner_url,
      std::string_view inner_options,
      std::string_view action = "read") {
    WebContentsConsoleObserver console_observer(shell()->web_contents());
    console_observer.SetPattern(kDelegationConsoleErrorPattern);
    EXPECT_EQ("inner_worker_error",
              RunNestedDedicatedWorker(outer_url, outer_options, inner_url,
                                       inner_options, action,
                                       /*defer_outer_terminate=*/true));
    ASSERT_TRUE(console_observer.Wait());
    ASSERT_EQ(1u, console_observer.messages().size());
    EXPECT_EQ(blink::mojom::ConsoleMessageLevel::kError,
              console_observer.messages()[0].log_level);
    EXPECT_TRUE(ExecJs(shell(),
                       "window.__pendingOuterWorker?.terminate();"
                       "delete window.__pendingOuterWorker;"));
  }
};

class CrossOriginStorageFeatureDisabledBrowserTest
    : public CrossOriginStorageBrowserTest {
 public:
  CrossOriginStorageFeatureDisabledBrowserTest()
      : CrossOriginStorageBrowserTest(
            /*enabled_features=*/{},
            /*disabled_features=*/{blink::features::kCrossOriginStorage}) {}
};

// A written resource whose bytes match the declared digest commits to `blobs/`,
// leaves `staging/` empty, and is readable back in full via `handle.getFile()`.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       WriteAndRequestFileHandle) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  EXPECT_EQ("ok", EvalJs(shell(),
                         WriteContentScript(kContent, kContentDigest, "'*'")));
  EXPECT_TRUE(BlobExistsOnDisk(kContentDigest));
  EXPECT_TRUE(StagingIsEmpty());

  EXPECT_EQ(kContent, EvalJs(shell(), RequestFileTextScript(kContentDigest)));
}

// The returned FileSystemFileHandle and File are named after the digest,
// report the stored size, provide "application/octet-stream" MIME type, and
// sanitize lastModified to Unix epoch 0.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       RequestFileHandleAttributes) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  ASSERT_EQ("ok", EvalJs(shell(),
                         WriteContentScript(kContent, kContentDigest, "'*'")));

  auto result = EvalJs(shell(), base::StrCat({R"(
    (async () => {
      const handle = await navigator.crossOriginStorage.getFileHandle(
          {algorithm: 'SHA-256', value: ')",
                                              kContentDigest, R"('});
      const file = await handle.getFile();
      return [handle.name, file.name, file.size, file.type, file.lastModified];
    })()
  )"}));
  const auto& list = result.ExtractList();
  ASSERT_EQ(5u, list.size());
  EXPECT_EQ(kContentDigest, list[0].GetString());
  EXPECT_EQ(kContentDigest, list[1].GetString());
  EXPECT_EQ(static_cast<int>(std::string_view(kContent).size()),
            list[2].GetInt());
  EXPECT_EQ("application/octet-stream", list[3].GetString());
  EXPECT_EQ(0, list[4].GetInt());
}

// Content that does not hash to the declared digest must be rejected on
// `writable.close()` with DataError, and must not leave anything behind in
// either `blobs/` or `staging/`.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       WriteDigestMismatchRejectedOnClose) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  EXPECT_EQ("DataError",
            EvalJs(shell(), WriteContentScript(kMismatchedContent,
                                               kContentDigest, "'*'")));
  EXPECT_FALSE(BlobExistsOnDisk(kContentDigest));
  EXPECT_TRUE(StagingIsEmpty());
}

// Reading a digest that was never stored reports NotFoundError.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest, RequestUnknownHash) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  EXPECT_EQ("NotFoundError",
            EvalJs(shell(), RequestReadHandleScript(kContentDigest)));
}

// A malformed hash is rejected in the renderer, before any IPC is sent.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       RequestFileHandleInvalidHash) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  EXPECT_EQ("TypeError", EvalJs(shell(), R"(
    (async () => {
      try {
        await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: 'too-short'});
        return 'ok';
      } catch (e) {
        return e.name;
      }
    })()
  )"));
}

// An uppercase digest is rejected rather than normalized: the spec requires
// /^[0-9a-f]{64}$/ and compares hash values with an exact string comparison.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       RequestFileHandleUppercaseHash) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  std::string uppercase_digest = base::ToUpperASCII(kContentDigest);
  EXPECT_EQ("TypeError", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      try {
        await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: ')",
                                                       uppercase_digest, R"('});
        return 'ok';
      } catch (e) {
        return e.name;
      }
    })()
  )"})));
}

// The algorithm name, unlike the value, is matched case-insensitively.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       RequestFileHandleAlgorithmIsCaseInsensitive) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  // Reaching the browser at all means validation passed; the entry itself was
  // never stored.
  EXPECT_EQ("NotFoundError",
            EvalJs(shell(), base::StrCat({R"(
    (async () => {
      try {
        await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'sha-256', value: ')",
                                          kContentDigest, R"('});
        return 'ok';
      } catch (e) {
        return e.name;
      }
    })()
  )"})));
}

// The cache is unpartitioned: content stored by one site with '*' sharing is
// readable by an unrelated site.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest, CrossOriginRead) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));
  ASSERT_EQ("ok",
            EvalJs(shell(), WriteContentScript(kSharedContent,
                                               kSharedContentDigest, "'*'")));

  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginB));
  EXPECT_EQ(kSharedContent,
            EvalJs(shell(), RequestFileTextScript(kSharedContentDigest)));
}

// Content shared with a specific origin is not disclosable to others and
// rejects with NotFoundError per the WICG spec (§3.1 & §8.4).
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       CrossOriginReadNotAllowed) {
  const std::string allowed_origin =
      https_server()->GetOrigin(kOriginC).Serialize();
  ASSERT_NO_FATAL_FAILURE(
      NavigateToHostWithAllowOrigin(kOriginA, allowed_origin));
  ASSERT_EQ("ok",
            EvalJs(shell(), WriteContentScript(
                                kContent, kContentDigest,
                                base::StrCat({"['", allowed_origin, "']"}))));

  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginB));
  EXPECT_EQ("NotFoundError",
            EvalJs(shell(), RequestFileTextScript(kContentDigest)));

  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginC));
  EXPECT_EQ(kContent, EvalJs(shell(), RequestFileTextScript(kContentDigest)));
}

// The storing origin can always read back what it stored, even when the
// sharing scope names only other origins.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest, StoringOriginCanRead) {
  const std::string allowed_origin =
      https_server()->GetOrigin(kOriginC).Serialize();
  ASSERT_NO_FATAL_FAILURE(
      NavigateToHostWithAllowOrigin(kOriginA, allowed_origin));
  ASSERT_EQ("ok",
            EvalJs(shell(), WriteContentScript(
                                kContent, kContentDigest,
                                base::StrCat({"['", allowed_origin, "']"}))));

  EXPECT_EQ(kContent, EvalJs(shell(), RequestFileTextScript(kContentDigest)));
}

// Read-only handles returned by `getFileHandle(hash)` (without
// `create: true`) must reject `createWritable()` and `remove()` so a renderer
// can never modify or delete a shared resource on disk.
// Calling `getFile()` on a `{create: true}` handle before writing must also
// reject with NotAllowedError so `{create: true}` is not an existence oracle.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       ReadHandleIsReadOnlyAndCreateHandleIsNotOracle) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));
  ASSERT_EQ("ok", EvalJs(shell(),
                         WriteContentScript(kContent, kContentDigest, "'*'")));

  // 1. A `{create: true}` handle on another origin cannot read existing bytes
  // before writing and verifying them itself.
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginB));
  EXPECT_EQ("NotAllowedError",
            EvalJs(shell(), base::StrCat({R"(
    (async () => {
      try {
        const createHandle =
            await navigator.crossOriginStorage.getFileHandle(
                {algorithm: 'SHA-256', value: ')",
                                          kContentDigest, R"('},
                {create: true});
        await createHandle.getFile();
        return 'ok';
      } catch (e) {
        return e.name;
      }
    })()
  )"})));

  // 2. A `{create: false}` read handle cannot call `createWritable()`.
  EXPECT_EQ("NotAllowedError",
            EvalJs(shell(), base::StrCat({R"(
    (async () => {
      try {
        const readHandle =
            await navigator.crossOriginStorage.getFileHandle(
                {algorithm: 'SHA-256', value: ')",
                                          kContentDigest, R"('});
        await readHandle.createWritable();
        return 'ok';
      } catch (e) {
        return e.name;
      }
    })()
  )"})));

  // 3. A `{create: false}` read handle cannot call `remove()`.
  EXPECT_EQ("NotAllowedError",
            EvalJs(shell(), base::StrCat({R"(
    (async () => {
      try {
        const readHandle =
            await navigator.crossOriginStorage.getFileHandle(
                {algorithm: 'SHA-256', value: ')",
                                          kContentDigest, R"('});
        await readHandle.remove();
        return 'ok';
      } catch (e) {
        return e.name;
      }
    })()
  )"})));
}

// Storing the same content twice is deduplicated rather than duplicated on
// disk, leaves staging empty, and both storing origins retain access.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest, WriteDeduplicates) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));
  ASSERT_EQ("ok",
            EvalJs(shell(), WriteContentScript(kSharedContent,
                                               kSharedContentDigest, "'*'")));

  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginB));
  EXPECT_EQ("ok",
            EvalJs(shell(), WriteContentScript(kSharedContent,
                                               kSharedContentDigest, "'*'")));

  EXPECT_TRUE(BlobExistsOnDisk(kSharedContentDigest));
  EXPECT_TRUE(StagingIsEmpty());
  EXPECT_EQ(kSharedContent,
            EvalJs(shell(), RequestFileTextScript(kSharedContentDigest)));

  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));
  EXPECT_EQ(kSharedContent,
            EvalJs(shell(), RequestFileTextScript(kSharedContentDigest)));
}

// A same-site origin (`sub.a.test`) can read an entry stored by `a.test` even
// when no `origins` sharing list was specified.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest, SameSiteCanRead) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));
  ASSERT_EQ("ok", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      try {
        const handle = await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: ')",
                                                kContentDigest, R"('},
            {create: true});
        const writable = await handle.createWritable();
        await writable.write(')",
                                                kContent, R"(');
        await writable.close();
        return 'ok';
      } catch (e) {
        return e.name;
      }
    })()
  )"})));

  ASSERT_NO_FATAL_FAILURE(NavigateToHost("sub.a.test"));
  EXPECT_EQ(kContent, EvalJs(shell(), RequestFileTextScript(kContentDigest)));

  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginB));
  EXPECT_EQ("NotFoundError",
            EvalJs(shell(), RequestFileTextScript(kContentDigest)));
}

// Visibility grants are additive and never downgrade earlier grants when the
// same content is stored again with a different `origins` list.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       VisibilityUpgradePreservesAllowedOrigins) {
  const std::string origin_b = https_server()->GetOrigin(kOriginB).Serialize();
  const std::string origin_c = https_server()->GetOrigin(kOriginC).Serialize();

  // Origin A stores with `origins: [origin_b]`.
  ASSERT_NO_FATAL_FAILURE(NavigateToHostWithAllowOrigin(kOriginA, origin_b));
  ASSERT_EQ("ok", EvalJs(shell(), WriteContentScript(
                                      kSharedContent, kSharedContentDigest,
                                      base::StrCat({"['", origin_b, "']"}))));

  // Origin B stores the same hash with `origins: [origin_c]`.
  ASSERT_NO_FATAL_FAILURE(NavigateToHostWithAllowOrigin(kOriginB, origin_c));
  ASSERT_EQ("ok", EvalJs(shell(), WriteContentScript(
                                      kSharedContent, kSharedContentDigest,
                                      base::StrCat({"['", origin_c, "']"}))));

  // Both Origin B and Origin C have read access, while an unlisted origin
  // (`d.test`) is still denied.
  EXPECT_EQ(kSharedContent,
            EvalJs(shell(), RequestFileTextScript(kSharedContentDigest)));

  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginC));
  EXPECT_EQ(kSharedContent,
            EvalJs(shell(), RequestFileTextScript(kSharedContentDigest)));

  ASSERT_NO_FATAL_FAILURE(NavigateToHost("d.test"));
  EXPECT_EQ("NotFoundError",
            EvalJs(shell(), RequestFileTextScript(kSharedContentDigest)));

  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));
  EXPECT_EQ(kSharedContent,
            EvalJs(shell(), RequestFileTextScript(kSharedContentDigest)));
}

// Random-access writes (`seek()` and `truncate()`) trigger on-disk rehashing on
// `close()`: a stream whose final bytes match the declared SHA-256 digest
// commits, while a seeked stream with mismatched final bytes rejects with
// DataError and leaves no staging files behind.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       WriteWithSeekAndTruncate) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  // 1. Seek back without truncating trailing bytes -> digest mismatch ->
  // DataError.
  EXPECT_EQ("DataError", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      try {
        const handle = await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: ')",
                                                       kContentDigest, R"('},
            {create: true, origins: '*'});
        const writable = await handle.createWritable();
        await writable.write('Hello, placeholder_extra_bytes');
        await writable.seek(7);
        await writable.write('Cross-Origin Storage!');
        await writable.close();
        return 'ok';
      } catch (e) {
        return e.name;
      }
    })()
  )"})));
  EXPECT_FALSE(BlobExistsOnDisk(kContentDigest));
  EXPECT_TRUE(StagingIsEmpty());

  // 2. Write, seek back to offset 7, overwrite, and truncate to 28 bytes so the
  // final on-disk content equals `kContent` ("Hello, Cross-Origin Storage!").
  EXPECT_EQ("ok", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      try {
        const handle = await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: ')",
                                                kContentDigest, R"('},
            {create: true, origins: '*'});
        const writable = await handle.createWritable();
        await writable.write('Hello, placeholder_extra_bytes');
        await writable.seek(7);
        await writable.write('Cross-Origin Storage!');
        await writable.truncate(28);
        await writable.close();
        return 'ok';
      } catch (e) {
        return e.name;
      }
    })()
  )"})));
  EXPECT_TRUE(BlobExistsOnDisk(kContentDigest));
  EXPECT_TRUE(StagingIsEmpty());

  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginB));
  EXPECT_EQ(kContent, EvalJs(shell(), RequestFileTextScript(kContentDigest)));
}

// Aborting an in-progress write (`writable.abort()`) deletes the staging file
// and does not commit a stale or partial entry to the registry.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       AbortedWriteLeavesNoStaleEntries) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  EXPECT_EQ("aborted", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      const handle = await navigator.crossOriginStorage.getFileHandle(
          {algorithm: 'SHA-256', value: ')",
                                                     kContentDigest, R"('},
          {create: true, origins: '*'});
      const writable = await handle.createWritable();
      await writable.write(')",
                                                     kContent, R"(');
      await writable.abort();
      return 'aborted';
    })()
  )"})));

  EXPECT_FALSE(BlobExistsOnDisk(kContentDigest));
  EXPECT_TRUE(StagingIsEmpty());
  EXPECT_EQ("NotFoundError",
            EvalJs(shell(), RequestReadHandleScript(kContentDigest)));
}

// Multiple concurrent writers targeting the same hash isolate their staging
// files so an aborted writer does not interfere with a committing writer, and
// concurrent commits deduplicate cleanly leaving `staging/` empty.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       ConcurrentWritersToSameHash) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  // 1. Two concurrent writers on `kSharedContentDigest`: writer 1 aborts while
  // writer 2 commits.
  EXPECT_EQ("ok", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      const handle1 = await navigator.crossOriginStorage.getFileHandle(
          {algorithm: 'SHA-256', value: ')",
                                                kSharedContentDigest, R"('},
          {create: true, origins: '*'});
      const handle2 = await navigator.crossOriginStorage.getFileHandle(
          {algorithm: 'SHA-256', value: ')",
                                                kSharedContentDigest, R"('},
          {create: true, origins: '*'});
      const writable1 = await handle1.createWritable();
      const writable2 = await handle2.createWritable();
      await Promise.all([
        writable1.write('partial content'),
        writable2.write(')",
                                                kSharedContent, R"(')
      ]);
      await Promise.all([
        writable1.abort(),
        writable2.close()
      ]);
      return 'ok';
    })()
  )"})));
  EXPECT_TRUE(BlobExistsOnDisk(kSharedContentDigest));
  EXPECT_TRUE(StagingIsEmpty());

  // 2. Two concurrent writers on `kContentDigest` both writing and closing at
  // the same time.
  EXPECT_EQ("ok", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      const handle1 = await navigator.crossOriginStorage.getFileHandle(
          {algorithm: 'SHA-256', value: ')",
                                                kContentDigest, R"('},
          {create: true, origins: '*'});
      const handle2 = await navigator.crossOriginStorage.getFileHandle(
          {algorithm: 'SHA-256', value: ')",
                                                kContentDigest, R"('},
          {create: true, origins: '*'});
      const writable1 = await handle1.createWritable();
      const writable2 = await handle2.createWritable();
      await Promise.all([
        writable1.write(')",
                                                kContent, R"('),
        writable2.write(')",
                                                kContent, R"(')
      ]);
      await Promise.all([
        writable1.close(),
        writable2.close()
      ]);
      return 'ok';
    })()
  )"})));
  EXPECT_TRUE(BlobExistsOnDisk(kContentDigest));
  EXPECT_TRUE(StagingIsEmpty());

  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginB));
  EXPECT_EQ(kSharedContent,
            EvalJs(shell(), RequestFileTextScript(kSharedContentDigest)));
  EXPECT_EQ(kContent, EvalJs(shell(), RequestFileTextScript(kContentDigest)));
}

// Per WICG § 4.3, `createWritable({keepExistingData: true})` must produce a
// stream whose contents start empty regardless of `keepExistingData`.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       CreateWritableKeepExistingDataStartsEmpty) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  EXPECT_EQ("ok", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      try {
        const handle = await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: ')",
                                                kContentDigest, R"('},
            {create: true, origins: '*'});
        const writable = await handle.createWritable({keepExistingData: true});
        await writable.write(')",
                                                kContent, R"(');
        await writable.close();
        return 'ok';
      } catch (e) {
        return e.name;
      }
    })()
  )"})));
  EXPECT_TRUE(BlobExistsOnDisk(kContentDigest));
  EXPECT_TRUE(StagingIsEmpty());
}

// `createSyncAccessHandle()` rejects with InvalidStateError whenever the handle
// is not in a bucket file system (WICG § 4.1).
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       CreateSyncAccessHandleRejectsWithInvalidStateError) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  EXPECT_EQ("InvalidStateError", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      const workerScript = `
        self.onmessage = async () => {
          try {
            const handle = await navigator.crossOriginStorage.getFileHandle(
                {algorithm: 'SHA-256', value: ')",
                                                               kContentDigest,
                                                               R"('},
                {create: true, origins: '*'});
            if (!handle.createSyncAccessHandle) {
              self.postMessage('not_exposed');
              return;
            }
            await handle.createSyncAccessHandle();
            self.postMessage('unexpected_success');
          } catch (e) {
            self.postMessage(e.name);
          }
        };
      `;
      const blob = new Blob([workerScript], {type: 'text/javascript'});
      const worker = new Worker(URL.createObjectURL(blob));
      return new Promise((resolve) => {
        worker.onmessage = (e) => resolve(e.data);
        worker.postMessage('start');
      });
    })()
  )"})));
}

// `queryPermission()` and `requestPermission()` report "granted" for read mode,
// report "granted" for write mode on writable handles, and resolve cleanly
// without rejecting (WICG § 4.1).
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       PermissionQueryAndRequest) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  EXPECT_EQ("ok", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      try {
        const writableHandle =
            await navigator.crossOriginStorage.getFileHandle(
                {algorithm: 'SHA-256', value: ')",
                                                kContentDigest, R"('},
                {create: true, origins: '*'});

        if (await writableHandle.queryPermission({mode: 'read'}) !==
            'granted') {
          return 'writable query read failed';
        }
        if (await writableHandle.queryPermission({mode: 'readwrite'}) !==
            'granted') {
          return 'writable query write failed';
        }
        if (await writableHandle.requestPermission({mode: 'read'}) !==
            'granted') {
          return 'writable request read failed';
        }
        if (await writableHandle.requestPermission({mode: 'readwrite'}) !==
            'granted') {
          return 'writable request write failed';
        }

        return 'ok';
      } catch (e) {
        return e.name;
      }
    })()
  )"})));
}

// Verifies that a read-only handle reports "denied" for write mode on both
// GetPermissionStatus and RequestPermission, while reporting "granted" for read
// mode, and resolves cleanly with kOk status (WICG § 4.1).
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       ReadOnlyHandlePermissionStatus) {
  auto hash = CrossOriginStorageHash::Create(
      blink::mojom::CrossOriginStorageAlgorithm::kSha256, kContentDigest);
  ASSERT_TRUE(hash.has_value());
  auto origin = url::Origin::Create(GURL("https://a.test"));
  auto access_spec = CrossOriginStorageAccessSpec::AllowedOrigins({});

  CrossOriginStorageFileHandleImpl handle(
      /*registry=*/nullptr, /*blob_storage_context=*/nullptr,
      /*file_system_access_manager=*/nullptr, *hash, origin, access_spec,
      /*is_writable=*/false, /*may_read=*/false);

  // 1. GetPermissionStatus: read mode -> GRANTED, write mode -> DENIED.
  base::test::TestFuture<blink::mojom::PermissionStatus> read_status_future;
  handle.GetPermissionStatus(
      blink::mojom::FileSystemAccessPermissionMode::kRead,
      read_status_future.GetCallback());
  EXPECT_EQ(blink::mojom::PermissionStatus::GRANTED, read_status_future.Get());

  base::test::TestFuture<blink::mojom::PermissionStatus> write_status_future;
  handle.GetPermissionStatus(
      blink::mojom::FileSystemAccessPermissionMode::kWrite,
      write_status_future.GetCallback());
  EXPECT_EQ(blink::mojom::PermissionStatus::DENIED, write_status_future.Get());

  // 2. RequestPermission: read mode -> (kOk, GRANTED), write mode -> (kOk,
  // DENIED).
  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         blink::mojom::PermissionStatus>
      req_read_future;
  handle.RequestPermission(blink::mojom::FileSystemAccessPermissionMode::kRead,
                           req_read_future.GetCallback());
  auto [read_err, read_perm] = req_read_future.Take();
  EXPECT_EQ(blink::mojom::FileSystemAccessStatus::kOk, read_err->status);
  EXPECT_EQ(blink::mojom::PermissionStatus::GRANTED, read_perm);

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         blink::mojom::PermissionStatus>
      req_write_future;
  handle.RequestPermission(blink::mojom::FileSystemAccessPermissionMode::kWrite,
                           req_write_future.GetCallback());
  auto [write_err, write_perm] = req_write_future.Take();
  EXPECT_EQ(blink::mojom::FileSystemAccessStatus::kOk, write_err->status);
  EXPECT_EQ(blink::mojom::PermissionStatus::DENIED, write_perm);
}

// Calling `getFile()` on an unwritten create handle must reject with
// NotAllowedError so that `{create: true}` cannot act as an existence oracle.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       GetFileOnUnwrittenHandleRejectsWithNotAllowedError) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  EXPECT_EQ("NotAllowedError", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      try {
        const handle = await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: ')",
                                                             kContentDigest,
                                                             R"('},
            {create: true, origins: '*'});
        await handle.getFile();
        return 'unexpected_success';
      } catch (e) {
        return e.name;
      }
    })()
  )"})));
}

// `isSameEntry()` returns true for handles addressing the same COS hash, false
// for different hashes, and rejects with NotAllowedError when compared with an
// OPFS handle (WICG § 4.1).
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest, IsSameEntryBehavior) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  EXPECT_EQ("ok", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      try {
        const handle1 = await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: ')",
                                                kContentDigest, R"('},
            {create: true, origins: '*'});
        const handle1Copy = await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: ')",
                                                kContentDigest, R"('},
            {create: true, origins: '*'});
        const handle2 = await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: ')",
                                                kSharedContentDigest, R"('},
            {create: true, origins: '*'});

        const same = await handle1.isSameEntry(handle1Copy);
        if (!same) return 'expected same to be true';

        const different = await handle1.isSameEntry(handle2);
        if (different) return 'expected different to be false';

        const root = await navigator.storage.getDirectory();
        const opfsFile = await root.getFileHandle('test.txt', {create: true});
        try {
          await handle1.isSameEntry(opfsFile);
          return 'expected OPFS comparison to reject';
        } catch (e) {
          if (e.name !== 'NotAllowedError') {
            return `wrong error for OPFS: ${e.name}`;
          }
        }

        // Spec § 5: Calling `isSameEntry(cosHandle)` on an OPFS handle keeps
        // standard File System behavior and resolves to `false`.
        const opfsComparedToCos = await opfsFile.isSameEntry(handle1);
        if (opfsComparedToCos) {
          return 'expected opfsFile.isSameEntry(handle1) to be false';
        }

        return 'ok';
      } catch (e) {
        return e.name;
      }
    })()
  )"})));
}

// `structuredClone()` and `postMessage()` preserve Cross-Origin Storage file
// handles (hash, origin, writability, and `may_read` state) across transfers.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       StructuredCloneAndPostMessage) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  EXPECT_EQ("ok", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      try {
        const handle = await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: ')",
                                                kContentDigest, R"('},
            {create: true, origins: '*'});

        const cloned = structuredClone(handle);
        if (!(await handle.isSameEntry(cloned))) {
          return 'cloned handle did not match original';
        }

        // Unwritten create handle stays unreadable after structuredClone.
        try {
          await cloned.getFile();
          return 'expected cloned getFile before write to reject';
        } catch (e) {
          if (e.name !== 'NotAllowedError') {
            return `unexpected error on cloned getFile: ${e.name}`;
          }
        }

        // Cloned create handle remains writable via postMessage.
        const posted = await new Promise((resolve) => {
          const channel = new MessageChannel();
          channel.port1.onmessage = (e) => resolve(e.data);
          channel.port2.postMessage(cloned);
        });
        if (!(await handle.isSameEntry(posted))) {
          return 'posted handle did not match original';
        }

        const writable = await posted.createWritable();
        await writable.write(')",
                                                kContent, R"(');
        await writable.close();

        // The handle that was written through becomes readable.
        const postedFile = await posted.getFile();
        if ((await postedFile.text()) !== ')",
                                                kContent, R"(') {
          return 'posted getFile content did not match';
        }

        // The pre-clone handle was not written through and remains unreadable.
        try {
          await handle.getFile();
          return 'expected pre-clone handle to remain unreadable';
        } catch (e) {
          if (e.name !== 'NotAllowedError') {
            return `unexpected error on pre-clone handle getFile: ${e.name}`;
          }
        }

        return 'ok';
      } catch (e) {
        return e.name;
      }
    })()
  )"})));
  EXPECT_TRUE(BlobExistsOnDisk(kContentDigest));
  EXPECT_TRUE(StagingIsEmpty());
}

// `isSameEntry()` with handles obtained by different origins must reject with
// NotAllowedError (`kPermissionDenied`) per WICG § 4.1.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       IsSameEntryCrossOriginRejected) {
  auto hash = CrossOriginStorageHash::Create(
      blink::mojom::CrossOriginStorageAlgorithm::kSha256, kContentDigest);
  ASSERT_TRUE(hash.has_value());
  auto origin_a = url::Origin::Create(GURL("https://a.test"));
  auto origin_b = url::Origin::Create(GURL("https://b.test"));
  auto access_spec = CrossOriginStorageAccessSpec::AllowedOrigins({});

  CrossOriginStorageFileHandleImpl handle_a(
      /*registry=*/nullptr, /*blob_storage_context=*/nullptr,
      file_system_access_manager(), *hash, origin_a, access_spec,
      /*is_writable=*/true, /*may_read=*/false);

  CrossOriginStorageFileHandleImpl handle_b(
      /*registry=*/nullptr, /*blob_storage_context=*/nullptr,
      file_system_access_manager(), *hash, origin_b, access_spec,
      /*is_writable=*/true, /*may_read=*/false);

  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token_b;
  handle_b.Transfer(token_b.InitWithNewPipeAndPassReceiver());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr, bool>
      same_entry_future;
  handle_a.IsSameEntry(std::move(token_b), same_entry_future.GetCallback());
  auto [err, is_same] = same_entry_future.Take();
  EXPECT_EQ(blink::mojom::FileSystemAccessStatus::kPermissionDenied,
            err->status);
  EXPECT_FALSE(is_same);
}

// Verifies `GetUniqueId()` rejects with `kNotSupportedError` on Cross-Origin
// Storage handles.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       GetUniqueIdReturnsNotSupportedError) {
  auto hash = CrossOriginStorageHash::Create(
      blink::mojom::CrossOriginStorageAlgorithm::kSha256, kContentDigest);
  ASSERT_TRUE(hash.has_value());
  auto origin = url::Origin::Create(GURL("https://a.test"));
  auto access_spec = CrossOriginStorageAccessSpec::AllowedOrigins({});

  CrossOriginStorageFileHandleImpl handle(
      /*registry=*/nullptr, /*blob_storage_context=*/nullptr,
      /*file_system_access_manager=*/nullptr, *hash, origin, access_spec,
      /*is_writable=*/true, /*may_read=*/false);

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         const std::string&>
      id_future;
  handle.GetUniqueId(id_future.GetCallback());
  auto [err, id] = id_future.Take();
  EXPECT_EQ(blink::mojom::FileSystemAccessStatus::kNotSupportedError,
            err->status);
  EXPECT_TRUE(id.empty());
}

// Writing an empty (0-byte) file with matching SHA-256 digest commits to
// `blobs/`, leaves `staging/` empty, and is readable back via `getFile()`.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest, WriteEmptyFileAndCommit) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  EXPECT_EQ("ok", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      try {
        const handle = await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: ')",
                                                kEmptyContentDigest, R"('},
            {create: true, origins: '*'});
        const writable = await handle.createWritable();
        await writable.close();
        return 'ok';
      } catch (e) {
        return e.name;
      }
    })()
  )"})));
  EXPECT_TRUE(BlobExistsOnDisk(kEmptyContentDigest));
  EXPECT_TRUE(StagingIsEmpty());

  EXPECT_EQ("", EvalJs(shell(), RequestFileTextScript(kEmptyContentDigest)));

  auto result = EvalJs(shell(), base::StrCat({R"(
    (async () => {
      const handle = await navigator.crossOriginStorage.getFileHandle(
          {algorithm: 'SHA-256', value: ')",
                                              kEmptyContentDigest, R"('});
      const file = await handle.getFile();
      return [file.size, await file.text()];
    })()
  )"}));
  const auto& list = result.ExtractList();
  ASSERT_EQ(2u, list.size());
  EXPECT_EQ(0, list[0].GetInt());
  EXPECT_EQ("", list[1].GetString());
}

// Calling `createWritable()` on a read-only handle (`is_writable_ == false`)
// must reject with `kPermissionDenied` (WICG § 4.1).
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       CreateWritableOnReadOnlyHandleRejects) {
  auto hash = CrossOriginStorageHash::Create(
      blink::mojom::CrossOriginStorageAlgorithm::kSha256, kContentDigest);
  ASSERT_TRUE(hash.has_value());
  auto origin = url::Origin::Create(GURL("https://a.test"));
  auto access_spec = CrossOriginStorageAccessSpec::AllowedOrigins({});

  CrossOriginStorageFileHandleImpl handle(
      /*registry=*/nullptr, /*blob_storage_context=*/nullptr,
      /*file_system_access_manager=*/nullptr, *hash, origin, access_spec,
      /*is_writable=*/false, /*may_read=*/false);

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
      writer_future;
  handle.CreateFileWriter(
      /*keep_existing_data=*/false, /*auto_close=*/false,
      blink::mojom::FileSystemAccessWritableFileStreamLockMode::kExclusive,
      writer_future.GetCallback());
  auto [err, writer_remote] = writer_future.Take();
  EXPECT_EQ(blink::mojom::FileSystemAccessStatus::kPermissionDenied,
            err->status);
  EXPECT_FALSE(writer_remote.is_valid());
}

// Calling `getFile()` on a newly created handle before writing rejects with
// NotAllowedError (existence oracle guard). Once the write succeeds and
// commits, the handle transitions to `may_read_ == true`, allowing subsequent
// reads.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest, GetFileAfterWriteCommit) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  EXPECT_EQ("ok", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      try {
        const handle = await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: ')",
                                                kContentDigest, R"('},
            {create: true, origins: '*'});

        try {
          await handle.getFile();
          return 'expected getFile before commit to reject';
        } catch (e) {
          if (e.name !== 'NotAllowedError') {
            return `unexpected error before commit: ${e.name}`;
          }
        }

        const writable = await handle.createWritable();
        await writable.write(')",
                                                kContent, R"(');
        await writable.close();

        const file = await handle.getFile();
        const text = await file.text();
        if (text !== ')",
                                                kContent, R"(') {
          return `unexpected content after commit: ${text}`;
        }

        return 'ok';
      } catch (e) {
        return e.name;
      }
    })()
  )"})));
  EXPECT_TRUE(BlobExistsOnDisk(kContentDigest));
  EXPECT_TRUE(StagingIsEmpty());
}

// Spec § 3.1: Invalid `origins` options (insecure origins, malformed URL
// strings, or sequences exceeding 100 entries) reject with TypeError.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       GetFileHandleInvalidOrigins) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  // 1. Insecure HTTP origin string.
  EXPECT_EQ("TypeError", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      try {
        await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: ')",
                                                       kContentDigest, R"('},
            {create: true, origins: 'http://insecure.test'});
        return 'unexpected_success';
      } catch (e) {
        return e.name;
      }
    })()
  )"})));

  // 2. Malformed origin string in sequence.
  EXPECT_EQ("TypeError", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      try {
        await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: ')",
                                                       kContentDigest, R"('},
            {create: true, origins: ['invalid-origin-string']});
        return 'unexpected_success';
      } catch (e) {
        return e.name;
      }
    })()
  )"})));

  // 3. Insecure HTTP origin in sequence.
  EXPECT_EQ("TypeError", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      try {
        await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: ')",
                                                       kContentDigest, R"('},
            {create: true, origins: ['http://insecure.test']});
        return 'unexpected_success';
      } catch (e) {
        return e.name;
      }
    })()
  )"})));

  // 4. Origins sequence exceeding maximum length of 100.
  EXPECT_EQ("TypeError", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      try {
        const largeList = Array(101).fill('https://a.test');
        await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: ')",
                                                       kContentDigest, R"('},
            {create: true, origins: largeList});
        return 'unexpected_success';
      } catch (e) {
        return e.name;
      }
    })()
  )"})));
}

// Calling stream operations on a writer that has already been closed or aborted
// rejects with an error.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       OperationsOnClosedOrAbortedWriterReject) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  // 1. Write after close rejects with TypeError.
  EXPECT_EQ("TypeError", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      try {
        const handle = await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: ')",
                                                       kContentDigest, R"('},
            {create: true, origins: '*'});
        const writable = await handle.createWritable();
        await writable.write(')",
                                                       kContent, R"(');
        await writable.close();
        await writable.write('additional bytes');
        return 'unexpected_success';
      } catch (e) {
        return e ? e.name : 'rejected_undefined';
      }
    })()
  )"})));

  // 2. Close after close rejects with TypeError.
  EXPECT_EQ("TypeError", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      try {
        const handle = await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: ')",
                                                       kContentDigest, R"('},
            {create: true, origins: '*'});
        const writable = await handle.createWritable();
        await writable.write(')",
                                                       kContent, R"(');
        await writable.close();
        await writable.close();
        return 'unexpected_success';
      } catch (e) {
        return e ? e.name : 'rejected_undefined';
      }
    })()
  )"})));

  // 3. Write after abort rejects with the abort reason.
  EXPECT_EQ("AbortError", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      try {
        const handle = await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: ')",
                                                        kContentDigest, R"('},
            {create: true, origins: '*'});
        const writable = await handle.createWritable();
        await writable.abort(new DOMException('aborted', 'AbortError'));
        await writable.write('additional bytes');
        return 'unexpected_success';
      } catch (e) {
        return e ? e.name : 'rejected_undefined';
      }
    })()
  )"})));

  // 4. Close after abort rejects with TypeError per WHATWG Streams
  // WritableStreamClose step 2 ("If state is 'closed' or 'errored', return a
  // promise rejected with a TypeError exception").
  EXPECT_EQ("TypeError", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      try {
        const handle = await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: ')",
                                                       kContentDigest, R"('},
            {create: true, origins: '*'});
        const writable = await handle.createWritable();
        await writable.abort(new DOMException('aborted', 'AbortError'));
        await writable.close();
        return 'unexpected_success';
      } catch (e) {
        return e ? e.name : 'rejected_undefined';
      }
    })()
  )"})));
}

// Verifies that a transfer token remains valid in the registry and can be
// queried via `IsSameEntry()` even after the originating
// `CrossOriginStorageFileHandleImpl` has been destroyed.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       TransferTokenSurvivesHandleDestruction) {
  auto hash = CrossOriginStorageHash::Create(
      blink::mojom::CrossOriginStorageAlgorithm::kSha256, kContentDigest);
  ASSERT_TRUE(hash.has_value());
  auto origin = url::Origin::Create(GURL("https://a.test"));
  auto access_spec = CrossOriginStorageAccessSpec::AllowedOrigins({});

  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token_b;
  {
    CrossOriginStorageFileHandleImpl handle_b(
        /*registry=*/nullptr, /*blob_storage_context=*/nullptr,
        file_system_access_manager(), *hash, origin, access_spec,
        /*is_writable=*/true, /*may_read=*/false);
    handle_b.Transfer(token_b.InitWithNewPipeAndPassReceiver());
  }

  CrossOriginStorageFileHandleImpl handle_a(
      /*registry=*/nullptr, /*blob_storage_context=*/nullptr,
      file_system_access_manager(), *hash, origin, access_spec,
      /*is_writable=*/true, /*may_read=*/false);

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr, bool>
      same_entry_future;
  handle_a.IsSameEntry(std::move(token_b), same_entry_future.GetCallback());
  auto [err, is_same] = same_entry_future.Take();
  EXPECT_EQ(blink::mojom::FileSystemAccessStatus::kOk, err->status);
  EXPECT_TRUE(is_same);
}

// Verifies that Cross-Origin Storage is accessible and functional inside a
// DedicatedWorker execution context, and that invalid hash/origins arguments
// reject with TypeError.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       DedicatedWorkerExecutionContext) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  EXPECT_EQ("ok", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      const workerScript = `
        self.onmessage = async () => {
          try {
            const handle = await navigator.crossOriginStorage.getFileHandle(
                {algorithm: 'SHA-256', value: ')",
                                                kSharedContentDigest, R"('},
                {create: true, origins: '*'});
            const writable = await handle.createWritable();
            await writable.write(')",
                                                kSharedContent, R"(');
            await writable.close();
          } catch (err) {
            self.postMessage('unexpected_valid_error:' + err.name);
            return;
          }
          try {
            await navigator.crossOriginStorage.getFileHandle(
                {algorithm: 'SHA-1', value: 'invalid'},
                {create: true, origins: 'http://insecure.test'});
            self.postMessage('unexpected_invalid_success');
            return;
          } catch (err) {
            if (err.name !== 'TypeError') {
              self.postMessage('unexpected_invalid_error:' + err.name);
              return;
            }
          }
          self.postMessage('ok');
        };
      `;
      const blob = new Blob([workerScript], {type: 'text/javascript'});
      const worker = new Worker(URL.createObjectURL(blob));
      return new Promise((resolve) => {
        worker.onmessage = (e) => resolve(e.data);
        worker.onerror = () => resolve('worker_error');
        worker.postMessage('start');
      });
    })()
  )"})));

  EXPECT_TRUE(BlobExistsOnDisk(kSharedContentDigest));
  EXPECT_TRUE(StagingIsEmpty());
}

// Verifies that Cross-Origin Storage is accessible and functional inside a
// `SharedWorker` execution context when `PermissionsPolicyForSharedWorkers`
// and delegation are enabled, and that invalid hash/origins arguments reject
// with `TypeError`.
IN_PROC_BROWSER_TEST_F(
    CrossOriginStorageSharedWorkerPermissionsPolicyBrowserTest,
    SharedWorkerExecutionContext) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  EXPECT_EQ("ok", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      const workerScript = `
        self.onconnect = (e) => {
          const port = e.ports[0];
          port.onmessage = async () => {
            try {
              const handle = await navigator.crossOriginStorage.getFileHandle(
                  {algorithm: 'SHA-256', value: ')",
                                                kSharedContentDigest, R"('},
                  {create: true, origins: '*'});
              const writable = await handle.createWritable();
              await writable.write(')",
                                                kSharedContent, R"(');
              await writable.close();
            } catch (err) {
              port.postMessage('unexpected_valid_error:' + err.name);
              return;
            }
            try {
              await navigator.crossOriginStorage.getFileHandle(
                  {algorithm: 'SHA-1', value: 'invalid'},
                  {create: true, origins: 'http://insecure.test'});
              port.postMessage('unexpected_invalid_success');
              return;
            } catch (err) {
              if (err.name !== 'TypeError') {
                port.postMessage('unexpected_invalid_error:' + err.name);
                return;
              }
            }
            port.postMessage('ok');
          };
        };
      `;
      const blob = new Blob([workerScript], {type: 'text/javascript'});
      const worker = new SharedWorker(
          URL.createObjectURL(blob), {allow: 'cross-origin-storage'});
      worker.port.start();
      return new Promise((resolve) => {
        worker.port.onmessage = (e) => resolve(e.data);
        worker.onerror = (e) => resolve('worker_error');
        worker.port.postMessage('start');
      });
    })()
  )"})));

  EXPECT_TRUE(BlobExistsOnDisk(kSharedContentDigest));
  EXPECT_TRUE(StagingIsEmpty());
}

// Verifies that Cross-Origin Storage is exposed in a ServiceWorker execution
// context (`Exposed=(Window,Worker)`), and that `getFileHandle()` rejects with
// NotAllowedError before hash/options validation (WICG § 3.1 & § 6).
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       ServiceWorkerExecutionContext) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  EXPECT_EQ("NotAllowedError", EvalJs(shell(), R"(
    (async () => {
      await navigator.serviceWorker.register('/cos_service_worker.js');
      const readyReg = await navigator.serviceWorker.ready;
      const channel = new MessageChannel();
      return new Promise((resolve) => {
        channel.port1.onmessage = (e) => resolve(e.data);
        readyReg.active.postMessage('start', [channel.port2]);
      });
    })()
  )"));

  EXPECT_FALSE(BlobExistsOnDisk(kSharedContentDigest));
  EXPECT_TRUE(StagingIsEmpty());
}

// Writing from a document without the Cross-Origin-Storage-Allow-Origin header
// drops candidate target origins (as ceiling is empty), logs a DevTools console
// warning, and restricts the entry to same-site baseline (WICG § 3.3 & § 7).
IN_PROC_BROWSER_TEST_F(
    CrossOriginStorageBrowserTest,
    AllowOriginHeaderDropsUnauthorizedOriginAndFallsBackToSameSite) {
  const std::string origin_b = https_server()->GetOrigin(kOriginB).Serialize();

  // Writer document has no Cross-Origin-Storage-Allow-Origin header.
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  WebContentsConsoleObserver console_observer(shell()->web_contents());
  console_observer.SetPattern("*Cross-Origin-Storage-Allow-Origin*");

  ASSERT_EQ("ok", EvalJs(shell(), WriteContentScript(
                                      kContent, kContentDigest,
                                      base::StrCat({"['", origin_b, "']"}))));

  // DevTools warning logged on creator frame.
  ASSERT_TRUE(console_observer.Wait());

  // Target origin B was dropped and cannot read the entry.
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginB));
  EXPECT_EQ("NotFoundError",
            EvalJs(shell(), RequestFileTextScript(kContentDigest)));

  // Storing origin A can still read it (same-site baseline).
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));
  EXPECT_EQ(kContent, EvalJs(shell(), RequestFileTextScript(kContentDigest)));
}

// The Cross-Origin-Storage-Allow-Origin header cannot use wildcard '*'; per
// WICG § 7, any invalid token causes the ceiling to fail closed to empty set.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       AllowOriginHeaderWildcardFailsClosed) {
  const std::string origin_b = https_server()->GetOrigin(kOriginB).Serialize();

  // Writer document serves Cross-Origin-Storage-Allow-Origin: *
  ASSERT_NO_FATAL_FAILURE(NavigateToHostWithAllowOrigin(kOriginA, "*"));

  WebContentsConsoleObserver console_observer(shell()->web_contents());
  console_observer.SetPattern("*Cross-Origin-Storage-Allow-Origin*");

  ASSERT_EQ("ok", EvalJs(shell(), WriteContentScript(
                                      kContent, kContentDigest,
                                      base::StrCat({"['", origin_b, "']"}))));

  // DevTools warning logged on creator frame.
  ASSERT_TRUE(console_observer.Wait());

  // Target origin B was dropped and cannot read the entry.
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginB));
  EXPECT_EQ("NotFoundError",
            EvalJs(shell(), RequestFileTextScript(kContentDigest)));

  // Storing origin A can still read it.
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));
  EXPECT_EQ(kContent, EvalJs(shell(), RequestFileTextScript(kContentDigest)));
}

// DedicatedWorker inherits the creator document's COS scope ceiling.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       DedicatedWorkerInheritsCreatorAllowOriginCeiling) {
  const std::string origin_b = https_server()->GetOrigin(kOriginB).Serialize();

  // Creator document with ceiling authorizing origin_b.
  ASSERT_NO_FATAL_FAILURE(NavigateToHostWithAllowOrigin(kOriginA, origin_b));

  EXPECT_EQ("ok", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      const workerScript = `
        self.onmessage = async () => {
          try {
            const handle = await navigator.crossOriginStorage.getFileHandle(
                {algorithm: 'SHA-256', value: ')",
                                                kContentDigest, R"('},
                {create: true, origins: [')",
                                                origin_b, R"(']});
            const writable = await handle.createWritable();
            await writable.write(')",
                                                kContent, R"(');
            await writable.close();
            self.postMessage('ok');
          } catch (err) {
            self.postMessage(err.name);
          }
        };
      `;
      const blob = new Blob([workerScript], {type: 'text/javascript'});
      const worker = new Worker(URL.createObjectURL(blob));
      return new Promise((resolve) => {
        worker.onmessage = (e) => resolve(e.data);
        worker.onerror = () => resolve('worker_error');
        worker.postMessage('start');
      });
    })()
  )"})));

  // Origin B can read the entry written by the dedicated worker.
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginB));
  EXPECT_EQ(kContent, EvalJs(shell(), RequestFileTextScript(kContentDigest)));
}

// SharedWorker inherits its creator document's COS scope ceiling, fixed at
// creation time and not modified by documents connecting later.
IN_PROC_BROWSER_TEST_F(
    CrossOriginStorageSharedWorkerPermissionsPolicyBrowserTest,
    SharedWorkerInheritsCreatorCeilingFixedAtCreation) {
  const std::string origin_b = https_server()->GetOrigin(kOriginB).Serialize();

  // Document 1 creates the shared worker with ceiling authorizing origin_b.
  ASSERT_NO_FATAL_FAILURE(NavigateToHostWithAllowOrigin(kOriginA, origin_b));

  EXPECT_EQ("ready", EvalJs(shell(), R"(
    new Promise((resolve) => {
      window.sharedWorker = new SharedWorker(
          '/cos_shared_worker_ceiling.js', {allow: 'cross-origin-storage'});
      window.sharedWorker.port.onmessage = (e) => {
        if (e.data === 'pong') {
          resolve('ready');
        }
      };
      window.sharedWorker.port.start();
      window.sharedWorker.port.postMessage({type: 'ping'});
    })
  )"));

  // Keep Document 1 alive in `shell()` and open Document 2 in a new window so
  // that the SharedWorker client count never drops to 0, ensuring the existing
  // worker instance (created by Document 1) is reused. Document 2 has NO
  // allow-origin header.
  Shell* shell2 = CreateBrowser();
  ASSERT_TRUE(
      NavigateToURL(shell2, https_server()->GetURL(kOriginA, "/empty.html")));

  EXPECT_EQ("ok", EvalJs(shell2, base::StrCat({R"(
    (async () => {
      const worker = new SharedWorker(
          '/cos_shared_worker_ceiling.js', {allow: 'cross-origin-storage'});
      worker.port.start();
      return new Promise((resolve) => {
        worker.port.onmessage = (e) => resolve(e.data);
        worker.port.postMessage({
          digest: ')",
                                               kContentDigest, R"(',
          content: ')",
                                               kContent, R"(',
          origins: [')",
                                               origin_b, R"(']
        });
      });
    })()
  )"})));

  // Origin B can read the entry written by the shared worker.
  ASSERT_TRUE(
      NavigateToURL(shell2, https_server()->GetURL(kOriginB, "/empty.html")));
  EXPECT_EQ(kContent, EvalJs(shell2, RequestFileTextScript(kContentDigest)));
}

// A Cross-Origin-Storage-Allow-Origin header with multiple comma-separated
// origins permits writing to all authorized origins.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       AllowOriginHeaderPermitsMultipleOrigins) {
  const std::string origin_b = https_server()->GetOrigin(kOriginB).Serialize();
  const std::string origin_c = https_server()->GetOrigin(kOriginC).Serialize();

  // Document on Origin A authorizes both Origin B and Origin C.
  ASSERT_NO_FATAL_FAILURE(NavigateToHostWithAllowOrigin(
      kOriginA, base::StrCat({origin_b, ", ", origin_c})));

  // Write content targeting both authorized origins.
  EXPECT_EQ("ok", EvalJs(shell(), WriteContentScript(
                                      kContent, kContentDigest,
                                      base::StrCat({"['", origin_b, "', '",
                                                    origin_c, "']"}))));

  // Both Origin B and Origin C can read the entry.
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginB));
  EXPECT_EQ(kContent, EvalJs(shell(), RequestFileTextScript(kContentDigest)));

  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginC));
  EXPECT_EQ(kContent, EvalJs(shell(), RequestFileTextScript(kContentDigest)));
}

// Nested DedicatedWorker inherits its parent worker's ceiling.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       NestedDedicatedWorkerInheritsCreatorAllowOriginCeiling) {
  const std::string origin_b = https_server()->GetOrigin(kOriginB).Serialize();

  // Creator document with ceiling authorizing origin_b.
  ASSERT_NO_FATAL_FAILURE(NavigateToHostWithAllowOrigin(kOriginA, origin_b));

  EXPECT_EQ("ok", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      const parentScript = `
        self.onmessage = (e) => {
          const child = new Worker(e.data.childUrl);
          child.onmessage = (msg) => self.postMessage(msg.data);
          child.onerror = () => self.postMessage('child_error');
          child.postMessage(e.data);
        };
      `;
      const parentBlob = new Blob([parentScript], {type: 'text/javascript'});
      const parent = new Worker(URL.createObjectURL(parentBlob));
      return new Promise((resolve) => {
        parent.onmessage = (e) => resolve(e.data);
        parent.onerror = () => resolve('parent_error');
        parent.postMessage({
          childUrl: new URL('/cos_child_worker.js', window.location.href).href,
          digest: ')",
                                                kContentDigest, R"(',
          content: ')",
                                                kContent, R"(',
          origins: [')",
                                                origin_b, R"(']
        });
      });
    })()
  )"})));

  // Origin B can read the entry written by the nested dedicated worker.
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginB));
  EXPECT_EQ(kContent, EvalJs(shell(), RequestFileTextScript(kContentDigest)));
}

// DedicatedWorker drops candidate origins outside the creator's ceiling and
// logs a DevTools console warning to the creator document.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       DedicatedWorkerRejectsOriginsOutsideAllowOriginCeiling) {
  const std::string origin_b = https_server()->GetOrigin(kOriginB).Serialize();
  const std::string origin_c = https_server()->GetOrigin(kOriginC).Serialize();

  // Creator document with ceiling authorizing only origin_b.
  ASSERT_NO_FATAL_FAILURE(NavigateToHostWithAllowOrigin(kOriginA, origin_b));

  WebContentsConsoleObserver console_observer(shell()->web_contents());
  console_observer.SetPattern("*Cross-Origin-Storage-Allow-Origin*");

  EXPECT_EQ("ok", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      const workerScript = `
        self.onmessage = async () => {
          try {
            const handle = await navigator.crossOriginStorage.getFileHandle(
                {algorithm: 'SHA-256', value: ')",
                                                kContentDigest, R"('},
                {create: true, origins: [')",
                                                origin_c, R"(']});
            const writable = await handle.createWritable();
            await writable.write(')",
                                                kContent, R"(');
            await writable.close();
            self.postMessage('ok');
          } catch (err) {
            self.postMessage(err.name);
          }
        };
      `;
      const blob = new Blob([workerScript], {type: 'text/javascript'});
      const worker = new Worker(URL.createObjectURL(blob));
      return new Promise((resolve) => {
        worker.onmessage = (e) => resolve(e.data);
        worker.onerror = () => resolve('worker_error');
        worker.postMessage('start');
      });
    })()
  )"})));

  // DevTools warning logged on creator frame.
  ASSERT_TRUE(console_observer.Wait());

  // Origin C was dropped and cannot read the entry.
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginC));
  EXPECT_EQ("NotFoundError",
            EvalJs(shell(), RequestFileTextScript(kContentDigest)));

  // Storing origin A can still read it (same-site baseline).
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));
  EXPECT_EQ(kContent, EvalJs(shell(), RequestFileTextScript(kContentDigest)));
}

// Connecting a document with broader ceiling permissions to an existing
// SharedWorker does NOT escalate the worker's ceiling permissions.
IN_PROC_BROWSER_TEST_F(
    CrossOriginStorageSharedWorkerPermissionsPolicyBrowserTest,
    SharedWorkerConnectionReuseDoesNotEscalateCeilingPermissions) {
  const std::string origin_b = https_server()->GetOrigin(kOriginB).Serialize();

  // Document 1 creates the shared worker with NO allow-origin header (empty
  // ceiling).
  ASSERT_TRUE(
      NavigateToURL(shell(), https_server()->GetURL(kOriginA, "/empty.html")));

  EXPECT_EQ("ready", EvalJs(shell(), R"(
    new Promise((resolve) => {
      window.sharedWorker = new SharedWorker(
          '/cos_shared_worker_ceiling.js', {allow: 'cross-origin-storage'});
      window.sharedWorker.port.onmessage = (e) => {
        if (e.data === 'pong') {
          resolve('ready');
        }
      };
      window.sharedWorker.port.start();
      window.sharedWorker.port.postMessage({type: 'ping'});
    })
  )"));

  WebContentsConsoleObserver console_observer(shell()->web_contents());
  console_observer.SetPattern("*Cross-Origin-Storage-Allow-Origin*");

  // Keep Document 1 alive in `shell()` and open Document 2 in a new window.
  // Document 2 serves an allow-origin header authorizing origin_b.
  Shell* shell2 = CreateBrowser();
  ASSERT_NO_FATAL_FAILURE(
      NavigateToHostWithAllowOrigin(kOriginA, origin_b, shell2));

  // Document 2 connects to the existing worker and asks it to write with
  // origins: [origin_b]. The worker's ceiling remains fixed to Document 1's
  // empty ceiling, so origin_b is dropped with a console warning.
  EXPECT_EQ("ok", EvalJs(shell2, base::StrCat({R"(
    (async () => {
      const worker = new SharedWorker(
          '/cos_shared_worker_ceiling.js', {allow: 'cross-origin-storage'});
      worker.port.start();
      return new Promise((resolve) => {
        worker.port.onmessage = (e) => resolve(e.data);
        worker.port.postMessage({
          digest: ')",
                                               kContentDigest, R"(',
          content: ')",
                                               kContent, R"(',
          origins: [')",
                                               origin_b, R"(']
        });
      });
    })()
  )"})));

  // DevTools warning logged on creator frame (Document 1).
  ASSERT_TRUE(console_observer.Wait());

  // Origin B cannot read the entry because the worker's ceiling dropped
  // origin_b.
  ASSERT_TRUE(
      NavigateToURL(shell2, https_server()->GetURL(kOriginB, "/empty.html")));
  EXPECT_EQ("NotFoundError",
            EvalJs(shell2, RequestFileTextScript(kContentDigest)));

  // Storing origin A can still read it.
  ASSERT_TRUE(
      NavigateToURL(shell2, https_server()->GetURL(kOriginA, "/empty.html")));
  EXPECT_EQ(kContent, EvalJs(shell2, RequestFileTextScript(kContentDigest)));
}

// Nested DedicatedWorker drops candidate origins outside the root creator's
// ceiling and logs a DevTools console warning to the creator document.
IN_PROC_BROWSER_TEST_F(
    CrossOriginStorageBrowserTest,
    NestedDedicatedWorkerRejectsOriginsOutsideAllowOriginCeiling) {
  const std::string origin_b = https_server()->GetOrigin(kOriginB).Serialize();
  const std::string origin_c = https_server()->GetOrigin(kOriginC).Serialize();

  // Creator document with ceiling authorizing only origin_b.
  ASSERT_NO_FATAL_FAILURE(NavigateToHostWithAllowOrigin(kOriginA, origin_b));

  WebContentsConsoleObserver console_observer(shell()->web_contents());
  console_observer.SetPattern("*Cross-Origin-Storage-Allow-Origin*");

  EXPECT_EQ("ok", EvalJs(shell(), base::StrCat({R"(
    (async () => {
      const parentScript = `
        self.onmessage = (e) => {
          const child = new Worker(e.data.childUrl);
          child.onmessage = (msg) => self.postMessage(msg.data);
          child.onerror = () => self.postMessage('child_error');
          child.postMessage(e.data);
        };
      `;
      const parentBlob = new Blob([parentScript], {type: 'text/javascript'});
      const parent = new Worker(URL.createObjectURL(parentBlob));
      return new Promise((resolve) => {
        parent.onmessage = (e) => resolve(e.data);
        parent.onerror = () => resolve('parent_error');
        parent.postMessage({
          childUrl: new URL('/cos_child_worker.js', window.location.href).href,
          digest: ')",
                                                kContentDigest, R"(',
          content: ')",
                                                kContent, R"(',
          origins: [')",
                                                origin_c, R"(']
        });
      });
    })()
  )"})));

  // DevTools warning logged on root creator frame.
  ASSERT_TRUE(console_observer.Wait());

  // Origin C was dropped and cannot read the entry.
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginC));
  EXPECT_EQ("NotFoundError",
            EvalJs(shell(), RequestFileTextScript(kContentDigest)));

  // Storing origin A can still read it (same-site baseline).
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));
  EXPECT_EQ(kContent, EvalJs(shell(), RequestFileTextScript(kContentDigest)));
}

// Verifies that a document served with `Permissions-Policy:
// cross-origin-storage=()` rejects both write and read `getFileHandle()`
// calls with `NotAllowedError`.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       WindowPermissionsPolicyDisabled) {
  // Feature is listed in `document.featurePolicy` and writable when enabled.
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));
  EXPECT_EQ(true, EvalJs(shell(),
                         "document.featurePolicy.features().includes("
                         "'cross-origin-storage')"));
  EXPECT_EQ("ok", EvalJs(shell(),
                         WriteContentScript(kContent, kContentDigest, "'*'")));
  EXPECT_TRUE(BlobExistsOnDisk(kContentDigest));
  EXPECT_TRUE(StagingIsEmpty());

  ASSERT_TRUE(NavigateToURL(
      shell(),
      https_server()->GetURL(kOriginA, "/permissions_policy_disallowed.html")));

  EXPECT_EQ("NotAllowedError",
            EvalJs(shell(), WriteContentScript(kSharedContent,
                                               kSharedContentDigest, "'*'")));
  EXPECT_FALSE(BlobExistsOnDisk(kSharedContentDigest));
  EXPECT_TRUE(StagingIsEmpty());
  EXPECT_EQ("NotAllowedError",
            EvalJs(shell(), RequestFileTextScript(kContentDigest)));
}

// Verifies that `DedicatedWorker` contexts inherit the creator document's
// `cross-origin-storage` Permissions Policy across top-level documents, nested
// `DedicatedWorker`s, and same-site cross-origin iframes (both allowed and
// disallowed).
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       DedicatedWorkerPermissionsPolicyInherited) {
  auto run_nested_worker = [&](ToRenderFrameHost target,
                               bool read_only = false) {
    const std::string inner_body =
        read_only ? base::StrCat({R"(
            try {
              const handle = await navigator.crossOriginStorage.getFileHandle(
                  {algorithm: 'SHA-256', value: ')",
                                  kSharedContentDigest, R"('});
              const file = await handle.getFile();
              self.postMessage(await file.text());
            } catch (err) {
              self.postMessage(err.name);
            })"})
                  : base::StrCat({R"(
            try {
              const handle = await navigator.crossOriginStorage.getFileHandle(
                  {algorithm: 'SHA-256', value: ')",
                                  kSharedContentDigest, R"('},
                  {create: true, origins: '*'});
              const writable = await handle.createWritable();
              await writable.write(')",
                                  kSharedContent, R"(');
              await writable.close();
              self.postMessage('ok');
            } catch (err) {
              self.postMessage(err.name);
            })"});
    return EvalJs(target, base::StrCat({R"(
      (async () => {
        const innerWorkerScript = `
          self.onmessage = async () => {)",
                                        inner_body, R"(
          };
        `;
        const outerWorkerScript = `
          self.onmessage = () => {
            const innerBlob = new Blob(
                [` + JSON.stringify(innerWorkerScript) + `],
                {type: 'text/javascript'});
            const innerWorker = new Worker(URL.createObjectURL(innerBlob));
            innerWorker.onmessage = (e) => self.postMessage(e.data);
            innerWorker.onerror = () => self.postMessage('inner_worker_error');
            innerWorker.postMessage('start');
          };
        `;
        const outerBlob = new Blob([outerWorkerScript],
                                   {type: 'text/javascript'});
        const outerWorker = new Worker(URL.createObjectURL(outerBlob));
        return new Promise((resolve) => {
          outerWorker.onmessage = (e) => resolve(e.data);
          outerWorker.onerror = () => resolve('outer_worker_error');
          outerWorker.postMessage('start');
        });
      })()
    )"}));
  };

  // Disallowed document: top-level and nested `DedicatedWorker`s reject with
  // `NotAllowedError`.
  ASSERT_TRUE(NavigateToURL(
      shell(),
      https_server()->GetURL(kOriginA, "/permissions_policy_disallowed.html")));
  EXPECT_EQ("NotAllowedError",
            EvalJs(shell(), base::StrCat({R"(
    (async () => {
      const workerScript = `
        self.onmessage = async () => {
          try {
            await navigator.crossOriginStorage.getFileHandle(
                {algorithm: 'SHA-256', value: ')",
                                          kSharedContentDigest, R"('},
                {create: true, origins: '*'});
            self.postMessage('unexpected_success');
          } catch (err) {
            self.postMessage(err.name);
          }
        };
      `;
      const blob = new Blob([workerScript], {type: 'text/javascript'});
      const worker = new Worker(URL.createObjectURL(blob));
      return new Promise((resolve) => {
        worker.onmessage = (e) => resolve(e.data);
        worker.onerror = () => resolve('worker_error');
        worker.postMessage('start');
      });
    })()
  )"})));
  EXPECT_EQ("NotAllowedError", run_nested_worker(shell()));
  EXPECT_FALSE(BlobExistsOnDisk(kSharedContentDigest));
  EXPECT_TRUE(StagingIsEmpty());

  // Allowed document: nested `DedicatedWorker` inherits policy and succeeds.
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));
  EXPECT_EQ("ok", run_nested_worker(shell()));
  EXPECT_TRUE(BlobExistsOnDisk(kSharedContentDigest));
  EXPECT_TRUE(StagingIsEmpty());

  // Same-site cross-origin iframe (`sub.a.test`) without delegation vs with
  // `allow="cross-origin-storage"`: `DedicatedWorker` follows the iframe's
  // policy.
  const GURL sub_origin_url =
      https_server()->GetURL("sub.a.test", "/empty.html");
  EXPECT_TRUE(ExecJs(shell(), R"(
    const unallowed = document.createElement('iframe');
    unallowed.id = 'worker_unallowed_sub_iframe';
    document.body.appendChild(unallowed);

    const allowed = document.createElement('iframe');
    allowed.id = 'worker_allowed_sub_iframe';
    allowed.allow = 'cross-origin-storage';
    document.body.appendChild(allowed);
  )"));
  ASSERT_TRUE(NavigateIframeToURL(
      shell()->web_contents(), "worker_unallowed_sub_iframe", sub_origin_url));
  ASSERT_TRUE(NavigateIframeToURL(shell()->web_contents(),
                                  "worker_allowed_sub_iframe", sub_origin_url));

  RenderFrameHost* unallowed_sub_child =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 0);
  RenderFrameHost* allowed_sub_child =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 1);
  ASSERT_TRUE(unallowed_sub_child);
  ASSERT_TRUE(allowed_sub_child);

  EXPECT_EQ("NotAllowedError", run_nested_worker(unallowed_sub_child));
  EXPECT_EQ("ok", run_nested_worker(allowed_sub_child));

  EXPECT_EQ("NotAllowedError",
            run_nested_worker(unallowed_sub_child, /*read_only=*/true));
  EXPECT_EQ(kSharedContent,
            run_nested_worker(allowed_sub_child, /*read_only=*/true));
}

// Verifies the Cross-Origin Storage spec step ordering in `getFileHandle()`:
// Permissions Policy rejection (`NotAllowedError`) precedes argument
// validation (`TypeError`).
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       PermissionsPolicyPrecedesArgumentValidation) {
  // Disallowed context: `NotAllowedError` precedes `TypeError`.
  ASSERT_TRUE(NavigateToURL(
      shell(),
      https_server()->GetURL(kOriginA, "/permissions_policy_disallowed.html")));
  EXPECT_EQ("NotAllowedError", EvalJs(shell(), kInvalidArgsScript));

  // Allowed context: invalid hash/origin arguments reject with `TypeError`.
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));
  EXPECT_EQ("TypeError", EvalJs(shell(), kInvalidArgsScript));
}

// Verifies Permissions Policy enforcement and delegation in iframes:
// - A cross-origin iframe without `allow="cross-origin-storage"` has the
//   feature disabled by default (`'self'`), and `getFileHandle()` rejects.
// - Delegating via `allow="cross-origin-storage"` enables the feature in a
//   cross-origin iframe: same-site cross-origin iframes (`sub.a.test`) execute
//   `getFileHandle()` end-to-end, while cross-site iframes (`b.test`) report
//   feature enablement in Blink (`getFileHandle()` in third-party contexts
//   awaits `StorageKey` partitioning support; see crbug.com/547302825).
// - A same-origin iframe inherits `'self'`, allowing storage operations.
// - A same-origin iframe with `allow="cross-origin-storage 'none'"` is
//   disallowed and rejects `getFileHandle()` with `NotAllowedError`.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       IframePermissionsPolicyEnforcementAndDelegation) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  // Cross-origin iframe on `kOriginB` without delegation.
  const GURL cross_origin_url = https_server()->GetURL(kOriginB, "/empty.html");
  EXPECT_TRUE(ExecJs(shell(), R"(
    const iframe = document.createElement('iframe');
    iframe.id = 'unallowed_cross_origin_iframe';
    document.body.appendChild(iframe);
  )"));
  ASSERT_TRUE(NavigateIframeToURL(shell()->web_contents(),
                                  "unallowed_cross_origin_iframe",
                                  cross_origin_url));

  RenderFrameHost* unallowed_child =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(unallowed_child);
  EXPECT_EQ(
      false,
      EvalJs(unallowed_child,
             "document.featurePolicy.allowsFeature('cross-origin-storage')"));
  EXPECT_EQ("NotAllowedError",
            EvalJs(unallowed_child,
                   WriteContentScript(kContent, kContentDigest, "'*'")));
  EXPECT_FALSE(BlobExistsOnDisk(kContentDigest));

  // Cross-site iframe on `kOriginB` with `allow="cross-origin-storage"`.
  // Blink's `featurePolicy` reflects delegation; end-to-end `getFileHandle()`
  // in cross-site iframes remains gated on third-party `StorageKey`
  // partitioning.
  EXPECT_TRUE(ExecJs(shell(), R"(
    const iframe = document.createElement('iframe');
    iframe.id = 'allowed_cross_origin_iframe';
    iframe.allow = 'cross-origin-storage';
    document.body.appendChild(iframe);
  )"));
  ASSERT_TRUE(NavigateIframeToURL(shell()->web_contents(),
                                  "allowed_cross_origin_iframe",
                                  cross_origin_url));

  RenderFrameHost* allowed_child =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 1);
  ASSERT_TRUE(allowed_child);
  EXPECT_EQ(
      true,
      EvalJs(allowed_child,
             "document.featurePolicy.allowsFeature('cross-origin-storage')"));
  EXPECT_EQ("TypeError", EvalJs(allowed_child, kInvalidArgsScript));
  EXPECT_EQ("NotAllowedError",
            EvalJs(allowed_child,
                   WriteContentScript(kContent, kContentDigest, "'*'")));
  EXPECT_FALSE(BlobExistsOnDisk(kContentDigest));

  // Same-origin iframe on `kOriginA` inherits `'self'` by default and can
  // write.
  const GURL same_origin_url = https_server()->GetURL(kOriginA, "/empty.html");
  EXPECT_TRUE(ExecJs(shell(), R"(
    const iframe = document.createElement('iframe');
    iframe.id = 'same_origin_iframe';
    document.body.appendChild(iframe);
  )"));
  ASSERT_TRUE(NavigateIframeToURL(shell()->web_contents(), "same_origin_iframe",
                                  same_origin_url));

  RenderFrameHost* same_origin_child =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 2);
  ASSERT_TRUE(same_origin_child);
  EXPECT_EQ(
      true,
      EvalJs(same_origin_child,
             "document.featurePolicy.allowsFeature('cross-origin-storage')"));
  EXPECT_EQ("ok", EvalJs(same_origin_child,
                         WriteContentScript(kContent, kContentDigest, "'*'")));
  EXPECT_TRUE(BlobExistsOnDisk(kContentDigest));
  EXPECT_TRUE(StagingIsEmpty());

  // Same-origin iframe with `allow="cross-origin-storage 'none'"` is
  // disallowed.
  EXPECT_TRUE(ExecJs(shell(), R"(
    const iframe = document.createElement('iframe');
    iframe.id = 'disallowed_same_origin_iframe';
    iframe.allow = "cross-origin-storage 'none'";
    document.body.appendChild(iframe);
  )"));
  ASSERT_TRUE(NavigateIframeToURL(shell()->web_contents(),
                                  "disallowed_same_origin_iframe",
                                  same_origin_url));

  RenderFrameHost* disallowed_same_origin_child =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 3);
  ASSERT_TRUE(disallowed_same_origin_child);
  EXPECT_EQ(
      false,
      EvalJs(disallowed_same_origin_child,
             "document.featurePolicy.allowsFeature('cross-origin-storage')"));
  EXPECT_EQ(
      "NotAllowedError",
      EvalJs(disallowed_same_origin_child,
             WriteContentScript(kSharedContent, kSharedContentDigest, "'*'")));
  EXPECT_FALSE(BlobExistsOnDisk(kSharedContentDigest));

  // Same-site cross-origin iframe (`sub.a.test`) is blocked by default
  // (`'self'`) without delegation, and `allow="cross-origin-storage"`
  // enables `getFileHandle()` end-to-end.
  const GURL same_site_cross_origin_url =
      https_server()->GetURL("sub.a.test", "/empty.html");
  EXPECT_TRUE(ExecJs(shell(), R"(
    const unallowedSub = document.createElement('iframe');
    unallowedSub.id = 'unallowed_same_site_cross_origin_iframe';
    document.body.appendChild(unallowedSub);

    const allowedSub = document.createElement('iframe');
    allowedSub.id = 'allowed_same_site_cross_origin_iframe';
    allowedSub.allow = 'cross-origin-storage';
    document.body.appendChild(allowedSub);
  )"));
  ASSERT_TRUE(NavigateIframeToURL(shell()->web_contents(),
                                  "unallowed_same_site_cross_origin_iframe",
                                  same_site_cross_origin_url));
  ASSERT_TRUE(NavigateIframeToURL(shell()->web_contents(),
                                  "allowed_same_site_cross_origin_iframe",
                                  same_site_cross_origin_url));

  RenderFrameHost* unallowed_sub_child =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 4);
  RenderFrameHost* allowed_sub_child =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 5);
  ASSERT_TRUE(unallowed_sub_child);
  ASSERT_TRUE(allowed_sub_child);

  EXPECT_EQ(
      false,
      EvalJs(unallowed_sub_child,
             "document.featurePolicy.allowsFeature('cross-origin-storage')"));
  EXPECT_EQ(
      "NotAllowedError",
      EvalJs(unallowed_sub_child,
             WriteContentScript(kSharedContent, kSharedContentDigest, "'*'")));
  EXPECT_FALSE(BlobExistsOnDisk(kSharedContentDigest));

  EXPECT_EQ(
      true,
      EvalJs(allowed_sub_child,
             "document.featurePolicy.allowsFeature('cross-origin-storage')"));
  EXPECT_EQ("ok", EvalJs(allowed_sub_child,
                         WriteContentScript(kSharedContent,
                                            kSharedContentDigest, "'*'")));
  EXPECT_TRUE(BlobExistsOnDisk(kSharedContentDigest));
  EXPECT_TRUE(StagingIsEmpty());

  // Read operations obey the same policy: disallowed iframes reject with
  // `NotAllowedError`, while delegated `sub.a.test` reads content written by
  // `a.test`.
  EXPECT_EQ("NotAllowedError",
            EvalJs(unallowed_sub_child, RequestFileTextScript(kContentDigest)));
  EXPECT_EQ("NotAllowedError", EvalJs(disallowed_same_origin_child,
                                      RequestFileTextScript(kContentDigest)));
  EXPECT_EQ(kContent,
            EvalJs(allowed_sub_child, RequestFileTextScript(kContentDigest)));

  // A parent document with `Permissions-Policy: cross-origin-storage=()` cannot
  // delegate access to child iframes even with `allow="cross-origin-storage"`.
  ASSERT_TRUE(NavigateToURL(
      shell(),
      https_server()->GetURL(kOriginA, "/permissions_policy_disallowed.html")));
  EXPECT_TRUE(ExecJs(shell(), R"(
    const sameOriginDelegated = document.createElement('iframe');
    sameOriginDelegated.id = 'parent_disallowed_same_origin_iframe';
    sameOriginDelegated.allow = 'cross-origin-storage';
    document.body.appendChild(sameOriginDelegated);

    const subOriginDelegated = document.createElement('iframe');
    subOriginDelegated.id = 'parent_disallowed_sub_iframe';
    subOriginDelegated.allow = 'cross-origin-storage';
    document.body.appendChild(subOriginDelegated);
  )"));
  ASSERT_TRUE(NavigateIframeToURL(shell()->web_contents(),
                                  "parent_disallowed_same_origin_iframe",
                                  same_origin_url));
  ASSERT_TRUE(NavigateIframeToURL(shell()->web_contents(),
                                  "parent_disallowed_sub_iframe",
                                  same_site_cross_origin_url));
  for (int i = 0; i < 2; ++i) {
    RenderFrameHost* child =
        ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), i);
    ASSERT_TRUE(child);
    EXPECT_EQ(
        false,
        EvalJs(child,
               "document.featurePolicy.allowsFeature('cross-origin-storage')"));
    EXPECT_EQ("NotAllowedError",
              EvalJs(child, RequestFileTextScript(kContentDigest)));
    EXPECT_EQ(
        "NotAllowedError",
        EvalJs(child, WriteContentScript("", kEmptyContentDigest, "'*'")));
  }
  EXPECT_FALSE(BlobExistsOnDisk(kEmptyContentDigest));

  // Sandboxed iframes without `allow-same-origin` run with an opaque origin
  // and reject Cross-Origin Storage with `NotAllowedError` even with
  // delegation.
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));
  EXPECT_TRUE(ExecJs(shell(), R"(
    const sandboxDefault = document.createElement('iframe');
    sandboxDefault.id = 'sandbox_default_iframe';
    sandboxDefault.sandbox = 'allow-scripts';
    document.body.appendChild(sandboxDefault);

    const sandboxAllow = document.createElement('iframe');
    sandboxAllow.id = 'sandbox_allow_iframe';
    sandboxAllow.sandbox = 'allow-scripts';
    sandboxAllow.allow = 'cross-origin-storage';
    document.body.appendChild(sandboxAllow);
  )"));
  ASSERT_TRUE(NavigateIframeToURL(shell()->web_contents(),
                                  "sandbox_default_iframe", same_origin_url));
  ASSERT_TRUE(NavigateIframeToURL(shell()->web_contents(),
                                  "sandbox_allow_iframe", same_origin_url));
  struct SandboxExpectation {
    int index;
    bool allows_feature;
    std::string_view expected_error;
  };
  for (const auto& test_case : std::vector<SandboxExpectation>{
           {0, false, kPolicyNotAllowedError},
           {1, true, kOpaqueNotAllowedError},
       }) {
    RenderFrameHost* sandbox_child = ChildFrameAt(
        shell()->web_contents()->GetPrimaryMainFrame(), test_case.index);
    ASSERT_TRUE(sandbox_child);
    EXPECT_EQ(
        test_case.allows_feature,
        EvalJs(sandbox_child,
               "document.featurePolicy.allowsFeature('cross-origin-storage')"));
    EXPECT_EQ(test_case.expected_error,
              EvalJs(sandbox_child,
                     RequestFileTextScript(kContentDigest,
                                           /*include_error_message=*/true)));
    EXPECT_EQ(test_case.expected_error,
              EvalJs(sandbox_child,
                     WriteContentScript("", kEmptyContentDigest, "'*'",
                                        /*include_error_message=*/true)));
  }
  EXPECT_FALSE(BlobExistsOnDisk(kEmptyContentDigest));
}

// Verifies that `SharedWorker`s reject Cross-Origin Storage `getFileHandle()`
// with `NotAllowedError` (without crashing the worker) when
// `PermissionsPolicyForSharedWorkers` is disabled, even from an allowed
// document, and that `NotAllowedError` precedes argument validation
// (`TypeError`).
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       SharedWorkerDisallowedWithoutPermissionsPolicyFeature) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  EXPECT_EQ("NotAllowedError",
            EvalJs(shell(), RunSharedWorkerScript("{name: 'no-allow'}")));
  EXPECT_EQ("NotAllowedError",
            EvalJs(shell(),
                   RunSharedWorkerScript(
                       "{name: 'with-allow', allow: 'cross-origin-storage'}")));
  EXPECT_EQ("NotAllowedError",
            EvalJs(shell(),
                   RunSharedWorkerScript("{name: 'invalid-no-allow'}",
                                         "/cos_shared_worker.js", "invalid")));
  EXPECT_EQ("NotAllowedError",
            EvalJs(shell(),
                   RunSharedWorkerScript("{name: 'invalid-with-allow', "
                                         "allow: 'cross-origin-storage'}",
                                         "/cos_shared_worker.js", "invalid")));
  EXPECT_FALSE(BlobExistsOnDisk(kSharedContentDigest));
  EXPECT_TRUE(StagingIsEmpty());
}

// Verifies Permissions Policy enforcement, delegation, reads, and connection
// reuse isolation for `SharedWorker`s when
// `PermissionsPolicyForSharedWorkers` is enabled.
IN_PROC_BROWSER_TEST_F(
    CrossOriginStorageSharedWorkerPermissionsPolicyBrowserTest,
    SharedWorkerPermissionsPolicyEnforcementAndDelegation) {
  // Disallowed document: `SharedWorker` without `allow` rejects with
  // `NotAllowedError`, and requesting `{allow: 'cross-origin-storage'}`
  // cannot bypass the document's policy.
  ASSERT_TRUE(NavigateToURL(
      shell(),
      https_server()->GetURL(kOriginA, "/permissions_policy_disallowed.html")));
  EXPECT_EQ(
      "NotAllowedError",
      EvalJs(shell(), RunSharedWorkerScript("{name: 'disallowed-no-allow'}")));
  EXPECT_EQ(
      "worker_error",
      EvalJs(shell(), RunSharedWorkerScript("{name: 'disallowed-with-allow', "
                                            "allow: 'cross-origin-storage'}")));
  EXPECT_FALSE(BlobExistsOnDisk(kSharedContentDigest));
  EXPECT_TRUE(StagingIsEmpty());

  // Allowed document: `SharedWorker` without `allow` fails with
  // `NotAllowedError`.
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));
  EXPECT_EQ(
      "NotAllowedError",
      EvalJs(shell(), RunSharedWorkerScript("{name: 'allowed-no-allow'}")));
  EXPECT_FALSE(BlobExistsOnDisk(kSharedContentDigest));
  EXPECT_TRUE(StagingIsEmpty());

  // Allowed document: `SharedWorker` with `allow='cross-origin-storage'`
  // writes and reads end-to-end.
  EXPECT_EQ("ok", EvalJs(shell(), RunSharedWorkerScript(
                                      "{name: 'allowed-with-allow', "
                                      "allow: 'cross-origin-storage'}")));
  EXPECT_TRUE(BlobExistsOnDisk(kSharedContentDigest));
  EXPECT_TRUE(StagingIsEmpty());

  EXPECT_EQ(
      "NotAllowedError",
      EvalJs(shell(), RunSharedWorkerScript("{name: 'allowed-read-no-allow'}",
                                            "/cos_shared_worker.js", "read")));
  EXPECT_EQ(
      kSharedContent,
      EvalJs(shell(), RunSharedWorkerScript("{name: 'allowed-read-with-allow', "
                                            "allow: 'cross-origin-storage'}",
                                            "/cos_shared_worker.js", "read")));

  // Keep a privileged `SharedWorker` alive and verify neither an allowed
  // client omitting `allow` nor a disallowed iframe requesting `allow` can
  // reuse it.
  EXPECT_EQ("ok", EvalJs(shell(), R"(
    (async () => {
      window.keptSharedWorker = new SharedWorker(
          '/cos_shared_worker.js',
          {name: 'shared-reuse', allow: 'cross-origin-storage'});
      return await new Promise((resolve) => {
        window.keptSharedWorker.port.onmessage = (e) => resolve(e.data);
        window.keptSharedWorker.onerror = () => resolve('worker_error');
        window.keptSharedWorker.port.start();
        window.keptSharedWorker.port.postMessage('write');
      });
    })()
  )"));
  EXPECT_EQ("worker_error",
            EvalJs(shell(), RunSharedWorkerScript("{name: 'shared-reuse'}")));

  EXPECT_TRUE(ExecJs(shell(), R"(
    const disallowedIframe = document.createElement('iframe');
    disallowedIframe.id = 'disallowed_reuse_iframe';
    document.body.appendChild(disallowedIframe);
  )"));
  ASSERT_TRUE(NavigateIframeToURL(
      shell()->web_contents(), "disallowed_reuse_iframe",
      https_server()->GetURL(kOriginA, "/permissions_policy_disallowed.html")));
  RenderFrameHost* disallowed_iframe =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(disallowed_iframe);
  EXPECT_EQ(
      "worker_error",
      EvalJs(disallowed_iframe,
             RunSharedWorkerScript(
                 "{name: 'shared-reuse', allow: 'cross-origin-storage'}")));

  // Cross-origin iframes combining iframe `allow` with `SharedWorker`
  // `{allow: 'cross-origin-storage'}`:
  // - `sub.a.test` without `allow` rejects both un-delegated writes and
  //   delegation requests (`worker_error`).
  // - `sub.a.test` with `allow="cross-origin-storage"` delegates end-to-end
  //   writes and reads when `{allow: 'cross-origin-storage'}` is requested.
  // - `b.test` with `allow="cross-origin-storage"` passes two-hop Blink
  //   delegation (`TypeError` for invalid args) while browser
  //   `IsThirdPartyContext()` still rejects valid calls (`NotAllowedError`).
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));
  EXPECT_TRUE(ExecJs(shell(), R"(
    const swUnallowedSub = document.createElement('iframe');
    swUnallowedSub.id = 'sw_unallowed_sub_iframe';
    document.body.appendChild(swUnallowedSub);

    const swAllowedSub = document.createElement('iframe');
    swAllowedSub.id = 'sw_allowed_sub_iframe';
    swAllowedSub.allow = 'cross-origin-storage';
    document.body.appendChild(swAllowedSub);

    const swAllowedCrossSite = document.createElement('iframe');
    swAllowedCrossSite.id = 'sw_allowed_cross_site_iframe';
    swAllowedCrossSite.allow = 'cross-origin-storage';
    document.body.appendChild(swAllowedCrossSite);
  )"));
  const GURL sub_origin_url =
      https_server()->GetURL("sub.a.test", "/empty.html");
  const GURL cross_origin_url = https_server()->GetURL(kOriginB, "/empty.html");
  ASSERT_TRUE(NavigateIframeToURL(shell()->web_contents(),
                                  "sw_unallowed_sub_iframe", sub_origin_url));
  ASSERT_TRUE(NavigateIframeToURL(shell()->web_contents(),
                                  "sw_allowed_sub_iframe", sub_origin_url));
  ASSERT_TRUE(NavigateIframeToURL(shell()->web_contents(),
                                  "sw_allowed_cross_site_iframe",
                                  cross_origin_url));

  RenderFrameHost* sw_unallowed_sub =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 0);
  RenderFrameHost* sw_allowed_sub =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 1);
  RenderFrameHost* sw_allowed_cross_site =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 2);
  ASSERT_TRUE(sw_unallowed_sub);
  ASSERT_TRUE(sw_allowed_sub);
  ASSERT_TRUE(sw_allowed_cross_site);

  EXPECT_EQ("NotAllowedError",
            EvalJs(sw_unallowed_sub,
                   RunSharedWorkerScript("{name: 'sub-unallowed-no-allow'}",
                                         "/cos_shared_worker.js", "read")));
  EXPECT_EQ("worker_error",
            EvalJs(sw_unallowed_sub,
                   RunSharedWorkerScript("{name: 'sub-unallowed-with-allow', "
                                         "allow: 'cross-origin-storage'}")));

  EXPECT_EQ("NotAllowedError",
            EvalJs(sw_allowed_sub,
                   RunSharedWorkerScript("{name: 'sub-allowed-no-allow'}",
                                         "/cos_shared_worker.js", "read")));
  EXPECT_EQ(kSharedContent,
            EvalJs(sw_allowed_sub,
                   RunSharedWorkerScript("{name: 'sub-allowed-with-allow', "
                                         "allow: 'cross-origin-storage'}",
                                         "/cos_shared_worker.js", "read")));
  EXPECT_EQ("ok",
            EvalJs(sw_allowed_sub,
                   RunSharedWorkerScript("{name: 'sub-allowed-with-allow', "
                                         "allow: 'cross-origin-storage'}")));

  EXPECT_EQ("TypeError", EvalJs(sw_allowed_cross_site,
                                RunSharedWorkerScript(
                                    "{name: 'b-allowed-with-allow-invalid', "
                                    "allow: 'cross-origin-storage'}",
                                    "/cos_shared_worker.js", "invalid")));
  EXPECT_EQ("NotAllowedError",
            EvalJs(sw_allowed_cross_site,
                   RunSharedWorkerScript("{name: 'b-allowed-with-allow', "
                                         "allow: 'cross-origin-storage'}")));

  // Opaque `data:` URL `SharedWorker`:
  // - Without `allow`, `getFileHandle()` rejects at Permissions Policy.
  // - With `{allow: 'cross-origin-storage'}` from a page with no declared
  //   policy, delegation reaches the opaque worker, which `IsOpaque()` still
  //   rejects with `NotAllowedError`.
  // - From a page with `Permissions-Policy: cross-origin-storage=(self)`,
  //   delegation to an opaque `data:` worker fails with `worker_error`.
  const std::string data_worker_url_expr = base::StrCat(
      {"'data:text/javascript,' + encodeURIComponent(`self.onconnect = (event) "
       "=> { const port = event.ports[0]; port.onmessage = async () => { try { "
       "await navigator.crossOriginStorage.getFileHandle({algorithm: "
       "'SHA-256', value: '",
       kSharedContentDigest,
       "'}, {create: true, origins: '*'}); port.postMessage('unexpected'); } "
       "catch (err) { port.postMessage(err.name + ':' + err.message); } }; "
       "};`)"});
  EXPECT_EQ(
      kPolicyNotAllowedError,
      EvalJs(shell(), RunSharedWorkerUrlExprScript(data_worker_url_expr,
                                                   "{name: 'data-no-allow'}")));
  EXPECT_EQ(kOpaqueNotAllowedError,
            EvalJs(shell(), RunSharedWorkerUrlExprScript(
                                data_worker_url_expr,
                                "{name: 'data-with-allow', "
                                "allow: 'cross-origin-storage'}")));

  ASSERT_TRUE(NavigateToURL(
      shell(),
      https_server()->GetURL(kOriginA, "/permissions_policy_self.html")));
  EXPECT_EQ("worker_error",
            EvalJs(shell(), RunSharedWorkerUrlExprScript(
                                data_worker_url_expr,
                                "{name: 'data-self-with-allow', "
                                "allow: 'cross-origin-storage'}")));
}

// Verifies that `SharedWorker`s enforce their own HTTP `Permissions-Policy`
// response header end-to-end and handle `getFileHandle()` called at top-level
// script evaluation without racing against `SetPermissionsPolicyHeader()`.
IN_PROC_BROWSER_TEST_F(
    CrossOriginStorageSharedWorkerPermissionsPolicyBrowserTest,
    SharedWorkerHeaderPolicyAndTopLevelEvaluation) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  // Worker script served with `Permissions-Policy: cross-origin-storage=()`
  // rejects `getFileHandle()` even when the creator document allows
  // delegation.
  EXPECT_EQ("NotAllowedError",
            EvalJs(shell(),
                   RunSharedWorkerScript("{name: 'header-disallowed', "
                                         "allow: 'cross-origin-storage'}",
                                         "/cos_shared_worker_disallowed.js")));
  EXPECT_FALSE(BlobExistsOnDisk(kSharedContentDigest));
  EXPECT_TRUE(StagingIsEmpty());

  // Worker script served with `Permissions-Policy: cross-origin-storage=*`
  // cannot escalate beyond the creator's missing `allow` delegation.
  EXPECT_EQ("NotAllowedError",
            EvalJs(shell(), RunSharedWorkerScript(
                                "{name: 'header-wildcard-no-allow'}",
                                "/cos_shared_worker_wildcard_header.js")));
  EXPECT_FALSE(BlobExistsOnDisk(kSharedContentDigest));
  EXPECT_TRUE(StagingIsEmpty());

  // Top-level evaluation without `allow` rejects with `NotAllowedError`
  // without crashing the worker.
  EXPECT_EQ(
      "NotAllowedError",
      EvalJs(shell(), RunSharedWorkerScript("{name: 'toplevel-no-allow'}",
                                            "/cos_shared_worker_toplevel.js")));
  EXPECT_FALSE(BlobExistsOnDisk(kSharedContentDigest));

  // Top-level evaluation with an HTTP `Permissions-Policy` response header
  // disallowing `cross-origin-storage` rejects cleanly.
  EXPECT_EQ("NotAllowedError",
            EvalJs(shell(), RunSharedWorkerScript(
                                "{name: 'toplevel-header-disallowed', "
                                "allow: 'cross-origin-storage'}",
                                "/cos_shared_worker_toplevel_disallowed.js")));
  EXPECT_FALSE(BlobExistsOnDisk(kSharedContentDigest));

  // Top-level evaluation with `allow='cross-origin-storage'` succeeds without
  // a spurious bad message on the unassociated broker/host pipes.
  EXPECT_EQ("ok", EvalJs(shell(), RunSharedWorkerScript(
                                      "{name: 'toplevel-allowed', "
                                      "allow: 'cross-origin-storage'}",
                                      "/cos_shared_worker_toplevel.js")));
  EXPECT_TRUE(BlobExistsOnDisk(kSharedContentDigest));
  EXPECT_TRUE(StagingIsEmpty());
}

// Verifies that when `blink::features::kCrossOriginStorage` is disabled,
// `cross-origin-storage` is omitted from `document.featurePolicy` and
// `navigator.crossOriginStorage` is not exposed.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageFeatureDisabledBrowserTest,
                       FeaturePolicyNotExposedWhenDisabled) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));

  EXPECT_EQ(false, EvalJs(shell(), "'crossOriginStorage' in navigator"));
  EXPECT_EQ(false, EvalJs(shell(),
                          "document.featurePolicy.features().includes("
                          "'cross-origin-storage')"));
  EXPECT_EQ(
      false,
      EvalJs(shell(),
             "document.featurePolicy.allowsFeature('cross-origin-storage')"));
}

// Verifies `Permissions-Policy` violation reporting via `ReportingObserver`
// in both enforce mode and `Permissions-Policy-Report-Only` mode.
IN_PROC_BROWSER_TEST_F(CrossOriginStorageBrowserTest,
                       WindowPermissionsPolicyReportingAndReportOnly) {
  // Enforce mode rejects with `NotAllowedError` and emits an enforce
  // violation report.
  ASSERT_TRUE(NavigateToURL(
      shell(),
      https_server()->GetURL(kOriginA, "/permissions_policy_disallowed.html")));
  EXPECT_EQ("NotAllowedError:enforce:cross-origin-storage", EvalJs(shell(), R"(
    (async () => {
      const reportPromise = new Promise((resolve) => {
        new ReportingObserver((reports) => resolve(reports[0]),
                              {types: ['permissions-policy-violation']})
            .observe();
      });
      let errName = 'unexpected_success';
      try {
        await navigator.crossOriginStorage.getFileHandle(
            {algorithm: 'SHA-256', value: '0'.repeat(64)});
      } catch (e) {
        errName = e.name;
      }
      const report = await reportPromise;
      return `${errName}:${report.body.disposition}:${report.body.featureId}`;
    })()
  )"));

  // Report-Only mode allows `getFileHandle()` to commit while emitting a
  // `'report'` violation report.
  ASSERT_TRUE(NavigateToURL(
      shell(), https_server()->GetURL(kOriginA,
                                      "/permissions_policy_report_only.html")));
  EXPECT_EQ(
      "ok:report:cross-origin-storage",
      EvalJs(shell(),
             base::StrCat({R"(
    (async () => {
      const reportPromise = new Promise((resolve) => {
        new ReportingObserver((reports) => resolve(reports[0]),
                              {types: ['permissions-policy-violation']})
            .observe();
      });
      const result = await )",
                           WriteContentScript(kContent, kContentDigest, "'*'"),
                           R"(;
      const report = await reportPromise;
      return `${result}:${report.body.disposition}:${report.body.featureId}`;
    })()
  )"})));
  EXPECT_TRUE(BlobExistsOnDisk(kContentDigest));
  EXPECT_TRUE(StagingIsEmpty());
}

// Verifies `DedicatedWorker` Permissions Policy enforcement via
// `DedicatedWorkerHost::IsFeatureEnabled()` when
// `PermissionsPolicyForDedicatedWorkers` is enabled: worker response headers,
// `WorkerOptions.allow` restrictions, non-escalation from disallowed documents,
// and top-level script evaluation without racing against
// `SetPermissionsPolicyHeader()`.
IN_PROC_BROWSER_TEST_F(
    CrossOriginStorageDedicatedWorkerPermissionsPolicyBrowserTest,
    DedicatedWorkerHeaderAllowOptionAndTopLevelEvaluation) {
  // Disallowed document: even a worker response carrying
  // `Permissions-Policy: cross-origin-storage=*` cannot escalate beyond its
  // creator document's policy, and requesting `{allow: 'cross-origin-storage'}`
  // fails worker creation.
  ASSERT_TRUE(NavigateToURL(
      shell(),
      https_server()->GetURL(kOriginA, "/permissions_policy_disallowed.html")));
  EXPECT_EQ(
      "NotAllowedError",
      EvalJs(shell(),
             RunDedicatedWorkerScript(
                 {.script_url = "/cos_dedicated_worker_wildcard_header.js"})));
  ASSERT_NO_FATAL_FAILURE(ExpectDedicatedWorkerDelegationError(
      shell(), RunDedicatedWorkerScript(
                   {.options_js = "{allow: 'cross-origin-storage'}"})));
  EXPECT_FALSE(BlobExistsOnDisk(kSharedContentDigest));
  EXPECT_TRUE(StagingIsEmpty());

  // Allowed document: worker response carrying
  // `Permissions-Policy: cross-origin-storage=()` rejects writes and invalid
  // args with `NotAllowedError` (preceding `TypeError`).
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));
  EXPECT_EQ("NotAllowedError",
            EvalJs(shell(),
                   RunDedicatedWorkerScript(
                       {.script_url = "/cos_dedicated_worker_disallowed.js"})));
  EXPECT_EQ(
      "NotAllowedError",
      EvalJs(shell(), RunDedicatedWorkerScript(
                          {.script_url = "/cos_dedicated_worker_disallowed.js",
                           .action = "invalid"})));
  EXPECT_FALSE(BlobExistsOnDisk(kSharedContentDigest));
  EXPECT_TRUE(StagingIsEmpty());

  // Allowed document: `WorkerOptions.allow` with `'none'` restricts access,
  // and a permissive worker response header cannot override it.
  EXPECT_EQ(
      "NotAllowedError",
      EvalJs(shell(),
             RunDedicatedWorkerScript(
                 {.options_js = R"({allow: "cross-origin-storage 'none'"})"})));
  EXPECT_EQ(
      "NotAllowedError",
      EvalJs(shell(),
             RunDedicatedWorkerScript(
                 {.script_url = "/cos_dedicated_worker_wildcard_header.js",
                  .options_js = R"({allow: "cross-origin-storage 'none'"})"})));
  EXPECT_FALSE(BlobExistsOnDisk(kSharedContentDigest));
  EXPECT_TRUE(StagingIsEmpty());

  // Top-level evaluation with an HTTP `Permissions-Policy` response header
  // disallowing `cross-origin-storage` rejects cleanly.
  EXPECT_EQ("NotAllowedError",
            EvalJs(shell(),
                   RunDedicatedWorkerScript(
                       {.script_url =
                            "/cos_dedicated_worker_toplevel_disallowed.js"})));
  EXPECT_FALSE(BlobExistsOnDisk(kSharedContentDigest));
  EXPECT_TRUE(StagingIsEmpty());

  // Top-level evaluation on an allowed worker succeeds without racing against
  // `SetPermissionsPolicyHeader()`.
  EXPECT_EQ("ok",
            EvalJs(shell(),
                   RunDedicatedWorkerScript(
                       {.script_url = "/cos_dedicated_worker_toplevel.js"})));
  EXPECT_TRUE(BlobExistsOnDisk(kSharedContentDigest));
  EXPECT_TRUE(StagingIsEmpty());

  // Subsequent reads and writes with an explicit allowing header follow the
  // same policy: allowed workers succeed, while header-disallowed and
  // `allow`-restricted workers reject with `NotAllowedError`.
  EXPECT_EQ(
      "ok",
      EvalJs(shell(),
             RunDedicatedWorkerScript(
                 {.script_url = "/cos_dedicated_worker_wildcard_header.js"})));
  EXPECT_EQ(kSharedContent,
            EvalJs(shell(), RunDedicatedWorkerScript({.action = "read"})));
  EXPECT_EQ(kSharedContent,
            EvalJs(shell(), RunDedicatedWorkerScript(
                                {.script_url =
                                     "/cos_dedicated_worker_wildcard_header.js",
                                 .action = "read"})));
  EXPECT_EQ(
      "NotAllowedError",
      EvalJs(shell(), RunDedicatedWorkerScript(
                          {.script_url = "/cos_dedicated_worker_disallowed.js",
                           .action = "read"})));
  EXPECT_EQ(
      "NotAllowedError",
      EvalJs(shell(),
             RunDedicatedWorkerScript(
                 {.options_js = R"({allow: "cross-origin-storage 'none'"})",
                  .action = "read"})));
}

// Verifies nested `DedicatedWorker` Permissions Policy inheritance when
// `PermissionsPolicyForDedicatedWorkers` is enabled, covering unrestricted
// outer workers as well as outer workers restricted by HTTP
// `Permissions-Policy` header or `WorkerOptions.allow` (even when the ancestor
// document allows COS).
IN_PROC_BROWSER_TEST_F(
    CrossOriginStorageDedicatedWorkerPermissionsPolicyBrowserTest,
    DedicatedWorkerNestedPermissionsPolicy) {
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));
  ASSERT_EQ("ok",
            EvalJs(shell(), WriteContentScript(kSharedContent,
                                               kSharedContentDigest, "'*'")));
  ASSERT_TRUE(BlobExistsOnDisk(kSharedContentDigest));

  // Unrestricted outer worker: inner worker follows its own header / `allow`.
  EXPECT_EQ(kSharedContent,
            RunNestedDedicatedWorker("/cos_dedicated_worker_nested_launcher.js",
                                     "{}", "/cos_dedicated_worker.js", "{}"));
  EXPECT_EQ(
      "NotAllowedError",
      RunNestedDedicatedWorker("/cos_dedicated_worker_nested_launcher.js", "{}",
                               "/cos_dedicated_worker_disallowed.js", "{}"));
  EXPECT_EQ(
      "NotAllowedError",
      RunNestedDedicatedWorker("/cos_dedicated_worker_nested_launcher.js", "{}",
                               "/cos_dedicated_worker.js",
                               R"({allow: "cross-origin-storage 'none'"})"));

  // Header-disallowed outer worker: inner workers inherit restriction and
  // cannot escalate via response header or `WorkerOptions.allow`.
  EXPECT_EQ("NotAllowedError",
            RunNestedDedicatedWorker(
                "/cos_dedicated_worker_nested_launcher_disallowed.js", "{}",
                "/cos_dedicated_worker.js", "{}"));
  EXPECT_EQ("NotAllowedError",
            RunNestedDedicatedWorker(
                "/cos_dedicated_worker_nested_launcher_disallowed.js", "{}",
                "/cos_dedicated_worker_wildcard_header.js", "{}"));
  ASSERT_NO_FATAL_FAILURE(ExpectNestedDedicatedWorkerDelegationError(
      "/cos_dedicated_worker_nested_launcher_disallowed.js", "{}",
      "/cos_dedicated_worker.js", "{allow: 'cross-origin-storage'}"));

  // `WorkerOptions.allow`-restricted outer worker: inner workers inherit
  // restriction and cannot escalate.
  EXPECT_EQ("NotAllowedError", RunNestedDedicatedWorker(
                                   "/cos_dedicated_worker_nested_launcher.js",
                                   R"({allow: "cross-origin-storage 'none'"})",
                                   "/cos_dedicated_worker.js", "{}"));
  EXPECT_EQ("NotAllowedError",
            RunNestedDedicatedWorker(
                "/cos_dedicated_worker_nested_launcher.js",
                R"({allow: "cross-origin-storage 'none'"})",
                "/cos_dedicated_worker_wildcard_header.js", "{}"));
  ASSERT_NO_FATAL_FAILURE(ExpectNestedDedicatedWorkerDelegationError(
      "/cos_dedicated_worker_nested_launcher.js",
      R"({allow: "cross-origin-storage 'none'"})", "/cos_dedicated_worker.js",
      "{allow: 'cross-origin-storage'}"));
}

// Verifies `blob:` and `data:` URL `DedicatedWorker`s (exercising local-scheme
// / headerless policy paths in
// `DedicatedWorkerHost::SetPermissionsPolicyHeader()`) and delegated
// cross-origin subframes when `PermissionsPolicyForDedicatedWorkers` is
// enabled.
IN_PROC_BROWSER_TEST_F(
    CrossOriginStorageDedicatedWorkerPermissionsPolicyBrowserTest,
    DedicatedWorkerLocalSchemeAndSubframeDelegation) {
  const std::string blob_worker_url_expr = base::StrCat(
      {"URL.createObjectURL(new Blob([`self.onmessage = async (msg) => { try { "
       "if (msg.data === 'read') { const handle = await "
       "navigator.crossOriginStorage.getFileHandle({algorithm: 'SHA-256', "
       "value: '",
       kSharedContentDigest,
       "'}); const file = await handle.getFile(); self.postMessage(await "
       "file.text()); } else { const handle = await "
       "navigator.crossOriginStorage.getFileHandle({algorithm: 'SHA-256', "
       "value: '",
       kSharedContentDigest,
       "'}, {create: true, origins: '*'}); const writable = await "
       "handle.createWritable(); await writable.write('",
       kSharedContent,
       "'); await writable.close(); self.postMessage('ok'); } } catch (err) { "
       "self.postMessage(err.name); } };`], {type: 'text/javascript'}))"});

  // Disallowed document: `blob:` worker inherits disallow and cannot escalate.
  ASSERT_TRUE(NavigateToURL(
      shell(),
      https_server()->GetURL(kOriginA, "/permissions_policy_disallowed.html")));
  EXPECT_EQ(
      "NotAllowedError",
      EvalJs(shell(), RunDedicatedWorkerUrlExprScript(blob_worker_url_expr)));
  ASSERT_NO_FATAL_FAILURE(ExpectDedicatedWorkerDelegationError(
      shell(), RunDedicatedWorkerUrlExprScript(
                   blob_worker_url_expr, "{allow: 'cross-origin-storage'}")));
  EXPECT_FALSE(BlobExistsOnDisk(kSharedContentDigest));
  EXPECT_TRUE(StagingIsEmpty());

  // Allowed document: `blob:` worker inherits allow by default and can be
  // restricted via `WorkerOptions.allow`.
  ASSERT_NO_FATAL_FAILURE(NavigateToHost(kOriginA));
  EXPECT_EQ("NotAllowedError",
            EvalJs(shell(), RunDedicatedWorkerUrlExprScript(
                                blob_worker_url_expr,
                                R"({allow: "cross-origin-storage 'none'"})")));
  EXPECT_FALSE(BlobExistsOnDisk(kSharedContentDigest));
  EXPECT_EQ(
      "ok",
      EvalJs(shell(), RunDedicatedWorkerUrlExprScript(blob_worker_url_expr)));
  EXPECT_TRUE(BlobExistsOnDisk(kSharedContentDigest));
  EXPECT_TRUE(StagingIsEmpty());
  EXPECT_EQ(kSharedContent,
            EvalJs(shell(), RunDedicatedWorkerUrlExprScript(
                                blob_worker_url_expr, "{}", "read")));
  EXPECT_EQ("NotAllowedError",
            EvalJs(shell(),
                   RunDedicatedWorkerUrlExprScript(
                       blob_worker_url_expr,
                       R"({allow: "cross-origin-storage 'none'"})", "read")));

  // Cross-origin iframes (`sub.a.test` and `b.test`):
  // - `sub.a.test` without `allow` rejects `DedicatedWorker` access and
  //   delegation attempts (`worker_error`).
  // - `sub.a.test` with `allow="cross-origin-storage"` delegates access to
  //   `DedicatedWorker`s, which can still be restricted by worker header or
  //   `WorkerOptions.allow`.
  // - `b.test` with `allow="cross-origin-storage"` passes Blink policy
  //   (`TypeError` for invalid args) while browser `IsThirdPartyContext()`
  //   still rejects valid calls (`NotAllowedError`).
  EXPECT_TRUE(ExecJs(shell(), R"(
    const dwUnallowedSub = document.createElement('iframe');
    dwUnallowedSub.id = 'dw_unallowed_sub_iframe';
    document.body.appendChild(dwUnallowedSub);

    const dwAllowedSub = document.createElement('iframe');
    dwAllowedSub.id = 'dw_allowed_sub_iframe';
    dwAllowedSub.allow = 'cross-origin-storage';
    document.body.appendChild(dwAllowedSub);

    const dwAllowedCrossSite = document.createElement('iframe');
    dwAllowedCrossSite.id = 'dw_allowed_cross_site_iframe';
    dwAllowedCrossSite.allow = 'cross-origin-storage';
    document.body.appendChild(dwAllowedCrossSite);
  )"));
  const GURL sub_origin_url =
      https_server()->GetURL("sub.a.test", "/empty.html");
  const GURL cross_origin_url = https_server()->GetURL(kOriginB, "/empty.html");
  ASSERT_TRUE(NavigateIframeToURL(shell()->web_contents(),
                                  "dw_unallowed_sub_iframe", sub_origin_url));
  ASSERT_TRUE(NavigateIframeToURL(shell()->web_contents(),
                                  "dw_allowed_sub_iframe", sub_origin_url));
  ASSERT_TRUE(NavigateIframeToURL(shell()->web_contents(),
                                  "dw_allowed_cross_site_iframe",
                                  cross_origin_url));

  RenderFrameHost* dw_unallowed_sub =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 0);
  RenderFrameHost* dw_allowed_sub =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 1);
  RenderFrameHost* dw_allowed_cross_site =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 2);
  ASSERT_TRUE(dw_unallowed_sub);
  ASSERT_TRUE(dw_allowed_sub);
  ASSERT_TRUE(dw_allowed_cross_site);

  EXPECT_EQ(
      "NotAllowedError",
      EvalJs(dw_unallowed_sub, RunDedicatedWorkerScript({.action = "read"})));
  ASSERT_NO_FATAL_FAILURE(ExpectDedicatedWorkerDelegationError(
      dw_unallowed_sub,
      RunDedicatedWorkerScript(
          {.options_js = "{allow: 'cross-origin-storage'}"})));

  EXPECT_EQ(
      kSharedContent,
      EvalJs(dw_allowed_sub, RunDedicatedWorkerScript({.action = "read"})));
  EXPECT_EQ("ok", EvalJs(dw_allowed_sub, RunDedicatedWorkerScript()));
  EXPECT_EQ("NotAllowedError",
            EvalJs(dw_allowed_sub,
                   RunDedicatedWorkerScript(
                       {.script_url = "/cos_dedicated_worker_disallowed.js",
                        .action = "read"})));
  EXPECT_EQ(
      "NotAllowedError",
      EvalJs(dw_allowed_sub,
             RunDedicatedWorkerScript(
                 {.options_js = R"({allow: "cross-origin-storage 'none'"})",
                  .action = "read"})));

  EXPECT_EQ("TypeError",
            EvalJs(dw_allowed_cross_site,
                   RunDedicatedWorkerScript({.action = "invalid"})));
  EXPECT_EQ("NotAllowedError",
            EvalJs(dw_allowed_cross_site, RunDedicatedWorkerScript()));

  // Opaque `data:` URL `DedicatedWorker`:
  // - Without `allow`, `getFileHandle()` rejects at Permissions Policy.
  // - With `{allow: 'cross-origin-storage'}` from a page with no declared
  //   policy, delegation reaches the opaque worker, which `IsOpaque()` still
  //   rejects with `NotAllowedError`.
  // - From a page with `Permissions-Policy: cross-origin-storage=(self)`,
  //   delegation to an opaque `data:` worker fails with `worker_error`.
  const std::string data_worker_url_expr = base::StrCat(
      {"'data:text/javascript,' + encodeURIComponent(`self.onmessage = async "
       "() => { try { await navigator.crossOriginStorage.getFileHandle("
       "{algorithm: 'SHA-256', value: '",
       kSharedContentDigest,
       "'}, {create: true, origins: '*'}); self.postMessage('unexpected'); } "
       "catch (err) { self.postMessage(err.name + ':' + err.message); } };`)"});
  EXPECT_EQ(
      kPolicyNotAllowedError,
      EvalJs(shell(), RunDedicatedWorkerUrlExprScript(data_worker_url_expr)));
  EXPECT_EQ(kOpaqueNotAllowedError,
            EvalJs(shell(), RunDedicatedWorkerUrlExprScript(
                                data_worker_url_expr,
                                "{allow: 'cross-origin-storage'}")));

  ASSERT_TRUE(NavigateToURL(
      shell(),
      https_server()->GetURL(kOriginA, "/permissions_policy_self.html")));
  ASSERT_NO_FATAL_FAILURE(ExpectDedicatedWorkerDelegationError(
      shell(), RunDedicatedWorkerUrlExprScript(
                   data_worker_url_expr, "{allow: 'cross-origin-storage'}")));
}

}  // namespace content
