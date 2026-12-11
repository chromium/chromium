// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_EXTENSION_TAB_PICKER_BROWSERTEST_BASE_H_
#define CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_EXTENSION_TAB_PICKER_BROWSERTEST_BASE_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/callback_list.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "chrome/browser/extensions/api/glic_private/glic_private_api_test_base.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/glic/test_support/scoped_page_context_eligibility.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/network/test/test_url_loader_factory.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "url/gurl.h"

namespace base {
class CommandLine;
}  // namespace base

namespace content {
class BrowserContext;
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace glic {
class GlicInstanceCoordinator;
}  // namespace glic

namespace net::test_server {
struct HttpRequest;
class HttpResponse;
}  // namespace net::test_server

namespace extensions {

class GlicExtensionTabPickerBaseFixture : public GlicPrivateApiTestBase {
 public:
  explicit GlicExtensionTabPickerBaseFixture(
      std::optional<std::string> picker_mode,
      bool enable_bfcache = false);
  ~GlicExtensionTabPickerBaseFixture() override;

  void SetUpCommandLine(base::CommandLine* command_line) override;
  void SetUpInProcessBrowserTestFixture() override;
  void SetUpOnMainThread() override;
  void TearDownOnMainThread() override;

 protected:
  GURL GeminiHostUrl() const;
  GURL AlphaUrl() const;
  GURL BetaUrl() const;
  GURL GammaUrl() const;
  GURL MakeTitledUrl(std::string_view host, std::string_view title) const;
  base::DictValue ParseJsonDict(const std::string& json) const;

  content::EvalJsResult SendExternalMessage(
      const content::ToRenderFrameHost& target,
      const std::string& type,
      const std::string& args_json = "undefined",
      int eval_options = content::EXECUTE_SCRIPT_DEFAULT_OPTIONS);

  tabs::TabInterface* GetActiveTab();
  void ActivateTabHandle(tabs::TabHandle handle);
  tabs::TabInterface* OpenNewTab(const GURL& url);
  glic::GlicInstanceCoordinator* coordinator();

  content::RenderFrameHost* FindPickerSubframe(
      content::WebContents* web_contents,
      std::string_view expected_query);
  content::RenderFrameHost* WaitForConnectedPickerSubframe(
      content::WebContents* web_contents,
      std::string_view expected_query,
      bool bypass_settling_window = true);
  void FocusPickerElement(content::RenderFrameHost* picker_rfh,
                          const std::string& focus_js);
  void SendTrustedKeyToPicker(content::RenderFrameHost* picker_rfh,
                              ui::DomKey key,
                              ui::DomCode code,
                              ui::KeyboardCode key_code,
                              bool shift = false);
  void OpenPickerMenuWithTrustedKey(content::RenderFrameHost* picker_rfh);
  void ClickTabRowWithTrustedKey(content::RenderFrameHost* picker_rfh,
                                 const std::string& tab_id);
  void SetupGeminiHostTab(content::WebContents* contents,
                          const std::string& conversation_id);
  std::string MintOpaqueTabIdForNegativeTest(
      content::WebContents* gemini_contents,
      tabs::TabInterface* tab);
  std::optional<std::string> GetExistingOpaqueTabId(
      content::WebContents* gemini_contents,
      tabs::TabInterface* tab);

 private:
  void OnWillCreateBrowserContextServices(content::BrowserContext* context);
  std::unique_ptr<net::test_server::HttpResponse> HandleHttpsRequest(
      const net::test_server::HttpRequest& request);

  glic::ScopedPageContextEligibilityForTesting scoped_eligibility_;
  glic::GlicTestEnvironment glic_test_environment_{
      glic::GlicTestEnvironmentConfig{.force_signin_and_glic_capability =
                                          false}};
  base::test::ScopedFeatureList feature_list_;
  base::CallbackListSubscription create_services_subscription_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  net::EmbeddedTestServer https_server_{net::EmbeddedTestServer::TYPE_HTTPS};
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_EXTENSION_TAB_PICKER_BROWSERTEST_BASE_H_
