// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_DRIVER_DRIVER_API_TEST_BASE_H_
#define CHROME_BROWSER_EXTENSIONS_API_DRIVER_DRIVER_API_TEST_BASE_H_

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/weak_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/extensions/extension_apitest.h"
#include "extensions/common/api/messaging/message.h"
#include "extensions/common/mojom/message_port.mojom.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_remote.h"

class GURL;
class Profile;

namespace base {
class CommandLine;
}  // namespace base

namespace content {
class NavigationThrottleRegistry;
class RenderFrameHost;
class RenderProcessHost;
class TestNavigationThrottleInserter;
class WebContents;
}  // namespace content

namespace extensions {

class Extension;
class TestExtensionDir;

// Shared base fixture and helpers for `chrome.driver` browser tests. Does not
// enable `kChromeDriverExtensionApi` or `--enable-extension-driver-api`.
class DriverApiTestBase : public ExtensionApiTest {
 public:
  DriverApiTestBase();
  DriverApiTestBase(const DriverApiTestBase&) = delete;
  DriverApiTestBase& operator=(const DriverApiTestBase&) = delete;
  ~DriverApiTestBase() override;

 protected:
  // The page that runs a BiDi mapper.
  static constexpr char kMapperUrl[] = "chrome-untrusted://bidi-mapper/";

  // The synchronous error thrown by `runtime.Port.postMessage()` after
  // disconnect.
  static constexpr char kDisconnectedPortError[] =
      "Attempting to use a disconnected port object";

  // Restricted mode requires `goog:sessionType: "restricted"` on `session.new`.
  static constexpr char kRestrictedCapabilities[] =
      R"({"capabilities":{"alwaysMatch":{"goog:sessionType":"restricted"}}})";

  static constexpr char kDriverManifest[] =
      R"({
           "name": "chrome.driver test",
           "version": "0.1",
           "manifest_version": 3,
           "background": {"service_worker": "script.js"},
           "permissions": ["driver"]
         })";

  // Helpers executed in test extension contexts (both service workers and
  // documents). Functions return strings so tests can assert outcomes
  // uniformly.
  static const char kScript[];

  // Captures `DispatchDisconnect` calls on a fake renderer-side `MessagePort`.
  class FakeMessagePort : public mojom::MessagePort {
   public:
    FakeMessagePort();
    FakeMessagePort(const FakeMessagePort&) = delete;
    FakeMessagePort& operator=(const FakeMessagePort&) = delete;
    ~FakeMessagePort() override;

    mojo::PendingAssociatedRemote<mojom::MessagePort> BindNewRemote();
    std::string WaitForDisconnect();
    bool WaitForClose();
    bool HasDisconnectError() const;

    // mojom::MessagePort:
    void DispatchDisconnect(const std::string& error) override;
    void DeliverMessage(Message message) override;

   private:
    void OnDisconnected();

    mojo::AssociatedReceiver<mojom::MessagePort> receiver_{this};
    base::test::TestFuture<std::string> disconnect_error_;
    base::test::TestFuture<void> closed_;
  };

  // Defers navigations to `kMapperUrl` in WebContents created while alive so
  // starting `chrome.driver.connect()` channels stay deterministically in the
  // starting state until `Resume()` is called or the host is destroyed.
  class ScopedMapperNavigationBlocker {
   public:
    ScopedMapperNavigationBlocker();
    ScopedMapperNavigationBlocker(const ScopedMapperNavigationBlocker&) =
        delete;
    ScopedMapperNavigationBlocker& operator=(
        const ScopedMapperNavigationBlocker&) = delete;
    ~ScopedMapperNavigationBlocker();

    void Resume();

   private:
    class DeferringThrottle;

    void OnWebContentsCreated(content::WebContents* web_contents);
    void MaybeAddThrottle(content::NavigationThrottleRegistry& registry);

    bool resumed_ = false;
    base::CallbackListSubscription subscription_;
    std::vector<std::unique_ptr<content::TestNavigationThrottleInserter>>
        inserters_;
    std::vector<base::WeakPtr<DeferringThrottle>> throttles_;
  };

  // Returns the BiDi command `method` with the id `id` as a JSON object
  // literal.
  static std::string Command(int id,
                             std::string_view method,
                             std::string_view params = "{}");

  // Returns a JS expression that posts the parsed JSON literal `json_literal`
  // on connection `index`.
  static std::string SendMessageExpression(int index,
                                           std::string_view json_literal);

  static bool Succeeded(const base::DictValue& response);
  static std::optional<std::string> GetErrorCode(
      const base::DictValue& response);

  [[nodiscard]] static bool WakeUpServiceWorker(const Extension& extension,
                                                Profile& profile);

  static std::vector<content::WebContents*> GetPages(const GURL& url);
  static size_t GetPageCount(const GURL& url);
  static size_t GetMapperCount();

  static content::RenderFrameHost* AddFrame(content::WebContents* tab,
                                            const GURL& url,
                                            size_t child_index = 0);

  const Extension* LoadTestExtension(const char* manifest,
                                     const LoadOptions& options = {});
  const Extension* LoadComponentTestExtension(const char* manifest);

  std::string Evaluate(const Extension& extension,
                       std::string_view expression,
                       Profile* profile = nullptr);
  std::string Send(const Extension& extension,
                   int index,
                   std::string_view json_literal);
  std::string TakeNext(const Extension& extension, int index);
  std::string CountReceived(const Extension& extension, int index);
  base::DictValue SendCommand(const Extension& extension,
                              int index,
                              std::string_view method,
                              std::string_view params = "{}");
  // Creates a restricted session with the non-navigable ACLs required by these
  // tests.
  bool CreateSession(const Extension& extension, int index);
  // Grants navigable test ACLs for `context`, isolating the WebDriver BiDi ACL
  // API.
  bool GrantContextAccess(const Extension& extension,
                          int index,
                          std::string_view context);
  // Waits until `context` (a top-level navigable) and its descendants on
  // connection `index` have reported at least `expected_count` distinct
  // contexts via `browsingContext.contextCreated`, then unsubscribes, revokes
  // the temporary read-only `browsingContext.contextCreated` ACL grant, and
  // verifies the port has no remaining queued messages.
  //
  // Preconditions: connection `index` must have no queued messages and no
  // active event subscriptions (in particular, an existing
  // `browsingContext.contextCreated` subscription covering `context` prevents
  // the mapper from replaying already-known contexts). Only covers frames whose
  // parent is already known when they attach (e.g., direct children of
  // `context`), not OOPIFs nested inside an unrestored same-origin iframe.
  [[nodiscard]] bool WaitForContextCount(const Extension& extension,
                                         int index,
                                         std::string_view context,
                                         size_t expected_count);

  std::vector<uint64_t> GetConnectionIds();
  size_t GetConnectionCount();
  [[nodiscard]] bool WaitForConnectionCount(size_t count);
  [[nodiscard]] bool WaitForPendingConnectionCount(size_t count);
  content::RenderProcessHost* GetWorkerProcess(const Extension& extension);

  int last_command_id_ = 0;

 private:
  // Sends a BiDi command on connection `index` without waiting for its
  // response, returning the assigned command ID or `std::nullopt` on send
  // failure.
  [[nodiscard]] std::optional<int> SendCommandAsync(
      const Extension& extension,
      int index,
      std::string_view method,
      std::string_view params = "{}");

  // Requests a temporary read-only ACL grant for
  // `browsingContext.contextCreated` on `context` over connection `index`,
  // returning the grant ID or `std::nullopt` on failure.
  [[nodiscard]] std::optional<std::string> GrantContextCreatedAccess(
      const Extension& extension,
      int index,
      std::string_view context);

  // Revokes `grant_id` on connection `index`.
  [[nodiscard]] bool RevokeAccess(const Extension& extension,
                                  int index,
                                  std::string_view grant_id);

  // Subscribes to `browsingContext.contextCreated` for `context` on connection
  // `index` and waits for the subscription response and at least
  // `expected_count` distinct contexts. Resets `subscription_id` on entry and
  // populates it once the subscription response arrives, leaving it
  // `std::nullopt` if the call fails before then and keeping it populated if
  // waiting subsequently fails.
  [[nodiscard]] bool SubscribeAndWaitForContexts(
      const Extension& extension,
      int index,
      std::string_view context,
      size_t expected_count,
      std::optional<std::string>& subscription_id);

  // Unsubscribes `subscription_id` on connection `index` and drains any
  // in-flight `browsingContext.contextCreated` events until the unsubscribe
  // response arrives.
  [[nodiscard]] bool UnsubscribeAndDrainContextEvents(
      const Extension& extension,
      int index,
      std::string_view subscription_id);

  std::vector<std::unique_ptr<TestExtensionDir>> extension_dirs_;
};

// Base fixture with both `kChromeDriverExtensionApi` and
// `--enable-extension-driver-api` enabled and wildcard host resolution.
class DriverApiTest : public DriverApiTestBase {
 public:
  DriverApiTest();
  DriverApiTest(const DriverApiTest&) = delete;
  DriverApiTest& operator=(const DriverApiTest&) = delete;
  ~DriverApiTest() override;

  void SetUpCommandLine(base::CommandLine* command_line) override;
  void SetUpOnMainThread() override;

 private:
  base::test::ScopedFeatureList feature_list_;
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_DRIVER_DRIVER_API_TEST_BASE_H_
