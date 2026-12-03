// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/devtools/devtools_window_testing.h"
#include "chrome/browser/glic/glic_network_throttler.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/browser_test.h"
#include "net/base/network_change_notifier.h"

namespace glic {
namespace {
class GlicNetworkThrottlingBrowserTest : public GlicBrowserTest {
 public:
  GlicNetworkThrottlingBrowserTest() {
    features_.InitWithFeatureState(features::kGlicNoWebview,
                                   Name() == "NoWebviewKeyValueSpec");
  }
  void SetUpCommandLine(base::CommandLine* cmd) override {
    GlicBrowserTest::SetUpCommandLine(cmd);
    cmd->AppendSwitchASCII(::switches::kGlicThrottleNetwork,
                           Name() == "OfflinePreset"
                               ? "offline"
                               : (Name() == "NoWebviewKeyValueSpec"
                                      ? "latency=250,download=200,upload=200"
                                      : "3g"));
  }
  void ExpectThrottled(content::RenderFrameHost* rfh, int lo, int hi) {
    int rtt = content::EvalJs(rfh, "navigator.connection.rtt").ExtractInt();
    EXPECT_TRUE(rtt >= lo && rtt <= hi) << rtt;
    base::TimeTicks t0 = base::TimeTicks::Now();
    EXPECT_EQ(true, content::EvalJs(rfh, content::JsReplace(
                                             "fetch($1,{cache:'no-store'}).then"
                                             "(r=>r.ok)",
                                             GetGuestURL())));
    EXPECT_GE(base::TimeTicks::Now() - t0, base::Milliseconds(lo - 50));
  }

 private:
  static std::string_view Name() {
    return testing::UnitTest::GetInstance()->current_test_info()->name();
  }
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(GlicNetworkThrottlingBrowserTest,
                       ThrottlesGuestReloadWorkersAndDebuggerExemption) {
  auto parse = GlicNetworkThrottler::ParseSpec;
  auto expect_spec = [&](std::string_view s, bool off, double l, double d,
                         double u, std::string_view t = "") {
    auto p = parse(s);
    ASSERT_TRUE(p) << s;
    auto ct = p->FindStr("connectionType");
    EXPECT_TRUE(p->FindBool("offline") == off &&
                p->FindDouble("latency") == l &&
                p->FindDouble("downloadThroughput") == d &&
                p->FindDouble("uploadThroughput") == u &&
                ct.value_or("") == t && !ct == t.empty())
        << s;
  };
  expect_spec("offline", true, 0, 0, 0, "none");
  expect_spec("3g", false, 400, 50000, 50000, "cellular3g");
  expect_spec("slow-4g", false, 150, 180000, 84375, "cellular4g");
  expect_spec("fast-4g", false, 60, 1012500, 168750, "cellular4g");
  expect_spec("3G , LATENCY = 800", false, 800, 50000, 50000, "cellular3g");
  expect_spec("download=0.2", false, 0, 125, -1);
  expect_spec("download=0", false, 0, 0, -1);
  expect_spec("3g,download=-1", false, 400, -1, 50000, "cellular3g");
  expect_spec("offline,offline=false,latency=50", false, 50, -1, -1);
  EXPECT_EQ(parse(""), parse("3g"));
  EXPECT_EQ(parse(" "), parse("3g"));
  EXPECT_EQ(parse("slow-3g"), parse("3g"));
  EXPECT_EQ(parse("fast-3g"), parse("slow-4g"));
  EXPECT_EQ(parse("4g"), parse("fast-4g"));
  for (std::string_view bad :
       {"none", "off", "bogus", ",", "latency=0", "latency=-1", "latency=nan",
        "latency=inf", "download=-5", "download=1e308", "upload=1e308",
        "3g,download=-0.5", "3g,upload=-0.1", "offline=2", "=10", "3g,bogus"}) {
    EXPECT_FALSE(parse(bad)) << bad;
  }
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  auto* guest = instance->host().GetGuestMainFrame();
  auto* wc = content::WebContents::FromRenderFrameHost(guest);
  ASSERT_TRUE(guest && wc);
  EXPECT_EQ("3g", content::EvalJs(guest, "navigator.connection.effectiveType"));
  ExpectThrottled(guest, 350, 450);
  EXPECT_FALSE(GlicNetworkThrottler::IsDebuggerAttached(guest));
  EXPECT_FALSE(GlicNetworkThrottler::IsDebuggerAttached(wc));
  auto* dt = DevToolsWindowTesting::OpenDevToolsWindowSync(wc, false);
  EXPECT_EQ("4g", content::EvalJs(guest, "navigator.connection.effectiveType"));
  EXPECT_LT(content::EvalJs(guest, "navigator.connection.rtt").ExtractInt(),
            350);
  EXPECT_TRUE(GlicNetworkThrottler::IsDebuggerAttached(guest));
  EXPECT_TRUE(GlicNetworkThrottler::IsDebuggerAttached(wc));
  for (const auto& h : content::DevToolsAgentHost::GetAll()) {
    if (h->GetURL().SchemeIs(content::kChromeDevToolsScheme)) {
      EXPECT_FALSE(h->IsAttached()) << h->GetURL();
    }
  }
  DevToolsWindowTesting::CloseDevToolsWindowSync(dt);
  EXPECT_FALSE(GlicNetworkThrottler::IsDebuggerAttached(guest));
  EXPECT_FALSE(GlicNetworkThrottler::IsDebuggerAttached(wc));
  EXPECT_EQ("3g", content::EvalJs(guest, "navigator.connection.effectiveType"));
  instance->host().Reload();
  ASSERT_OK(WaitForGlicClient(instance));
  guest = instance->host().GetGuestMainFrame();
  EXPECT_EQ("3g", content::EvalJs(guest, "navigator.connection.effectiveType"));
  constexpr char kSwJs[] =
      "new Promise(r=>{const w=new SharedWorker('data:text/javascript,onconnec"
      "t=e=>{e.ports[0].postMessage(navigator.connection.effectiveType);close("
      ")}');w.port.onmessage=e=>r(e.data)})";
  EXPECT_EQ("3g", content::EvalJs(guest, kSwJs));
  const std::string_view kSw = content::DevToolsAgentHost::kTypeSharedWorker;
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !std::ranges::contains(content::DevToolsAgentHost::GetOrCreateAll(),
                                  kSw, &content::DevToolsAgentHost::GetType);
  }));
  EXPECT_FALSE(std::ranges::contains(content::DevToolsAgentHost::GetAll(), kSw,
                                     &content::DevToolsAgentHost::GetType));
  EXPECT_EQ("3g", content::EvalJs(guest, kSwJs));
}

IN_PROC_BROWSER_TEST_F(GlicNetworkThrottlingBrowserTest, OfflinePreset) {
  net::NetworkChangeNotifier::NotifyObserversOfMaxBandwidthChangeForTests(
      10.0, net::NetworkChangeNotifier::CONNECTION_WIFI);
  auto* tab = GetTabListInterface()->GetActiveTab()->GetContents();
  EXPECT_TRUE(content::NavigateToURL(tab, GetSimpleTestUrl()));
  EXPECT_EQ(true, content::EvalJs(tab, "navigator.onLine"));
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  auto* webui = instance->host().webui_contents();
  ASSERT_TRUE(webui && content::WaitForLoadStop(webui));
  EXPECT_EQ(false, content::EvalJs(webui, "navigator.onLine"));
  ASSERT_OK(
      RunUntilEqual([&] { return instance->host().GetPrimaryWebUiState(); },
                    mojom::WebUiState::kError));
}

IN_PROC_BROWSER_TEST_F(GlicNetworkThrottlingBrowserTest,
                       NoWebviewKeyValueSpec) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  ExpectThrottled(instance->host().GetGuestMainFrame(), 200, 300);
}
}  // namespace
}  // namespace glic
