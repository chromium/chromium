// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/cast_receiver/browser/bindings_message_port_connector.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/metrics/field_trial_params.h"
#include "base/run_loop.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/cast/message_port/message_port.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "net/base/net_errors.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/messaging/web_message_port.h"
#include "url/gurl.h"

namespace cast_receiver {
namespace {

using ConnectTrigger = BindingsMessagePortConnector::ConnectTrigger;
using testing::_;
using testing::NiceMock;

constexpr char kExpectedConnectAction[] = "cast.master.connect";  // nocheck
constexpr char kTriggerHistogram[] = "Cast.Receiver.BindingsConnectTrigger";
constexpr char kDelayHistogram[] = "Cast.Receiver.BindingsConnectDelay";

// Parses the JSON handshake emitted by NamedMessagePortConnector and verifies
// it has the expected connect action and a non-empty generation token.
std::string ExpectConnectMessageAndExtractToken(
    const std::u16string& message_utf16) {
  std::optional<base::DictValue> dict = base::JSONReader::ReadDict(
      base::UTF16ToUTF8(message_utf16), base::JSON_PARSE_RFC);
  EXPECT_TRUE(dict.has_value()) << "Invalid JSON: " << message_utf16;
  if (!dict) {
    return std::string();
  }
  std::optional<std::string_view> action = dict->FindStr("action");
  EXPECT_TRUE(action.has_value());
  if (action) {
    EXPECT_EQ(*action, kExpectedConnectAction);
  }
  std::optional<std::string_view> token = dict->FindStr("token");
  EXPECT_TRUE(token.has_value());
  if (!token) {
    return std::string();
  }
  EXPECT_FALSE(token->empty());
  return std::string(*token);
}

class MockClient : public BindingsMessagePortConnector::Client {
 public:
  MOCK_METHOD(std::vector<ApiBinding>, GetAllBindings, (), (override));
  MOCK_METHOD(void,
              Connect,
              (const std::string& port_name,
               std::unique_ptr<cast_api_bindings::MessagePort> port),
              (override));
  MOCK_METHOD(void, OnError, (), (override));
};

class DummyMessageReceiver : public blink::WebMessagePort::MessageReceiver {
 public:
  bool OnMessage(blink::WebMessagePort::Message message) override {
    return true;
  }

  void OnPipeError() override {
    pipe_errored_ = true;
    if (pipe_error_quit_closure_) {
      std::move(pipe_error_quit_closure_).Run();
    }
  }

  void WaitForPipeError() {
    if (pipe_errored_) {
      return;
    }
    base::RunLoop run_loop;
    pipe_error_quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
    pipe_error_quit_closure_.Reset();
  }

 private:
  bool pipe_errored_ = false;
  base::OnceClosure pipe_error_quit_closure_;
};

struct PostedConnectMessage {
  content::GlobalRenderFrameHostId target_rfh_id;
  GURL target_url;
  std::u16string message;
  std::vector<blink::WebMessagePort> ports;
};

struct InjectedScriptRecord {
  content::GlobalRenderFrameHostId target_rfh_id;
  GURL url;
};

class TestBindingsMessagePortConnector : public BindingsMessagePortConnector {
 public:
  TestBindingsMessagePortConnector(content::WebContents* web_contents,
                                   Client& client)
      : BindingsMessagePortConnector(web_contents, client) {}

  std::vector<PostedConnectMessage>& posted_messages() {
    return posted_messages_;
  }

  const std::vector<InjectedScriptRecord>& injected_scripts() const {
    return injected_scripts_;
  }

 protected:
  void PostMessageToPage(content::Page& page,
                         const std::u16string& message,
                         std::vector<blink::WebMessagePort> ports) override {
    PostedConnectMessage entry;
    entry.target_rfh_id = page.GetMainDocument().GetGlobalId();
    entry.target_url = page.GetMainDocument().GetLastCommittedURL();
    entry.message = message;
    entry.ports = std::move(ports);
    posted_messages_.push_back(std::move(entry));
  }

  void InjectScriptsForURL(
      const GURL& url,
      content::RenderFrameHost& render_frame_host) override {
    injected_scripts_.push_back({render_frame_host.GetGlobalId(), url});
    BindingsMessagePortConnector::InjectScriptsForURL(url, render_frame_host);
  }

 private:
  std::vector<PostedConnectMessage> posted_messages_;
  std::vector<InjectedScriptRecord> injected_scripts_;
};

// Ensures ScopedFeatureList is initialized before BrowserTaskEnvironment and
// destroyed after it.
class ScopedFeatureListInit {
 protected:
  ScopedFeatureListInit() = default;

  explicit ScopedFeatureListInit(const base::Feature& disabled_feature) {
    feature_list_.InitAndDisableFeature(disabled_feature);
  }

  ScopedFeatureListInit(const base::Feature& enabled_feature,
                        const base::FieldTrialParams& params) {
    feature_list_.InitAndEnableFeatureWithParameters(enabled_feature, params);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class BindingsMessagePortConnectorTest
    : private ScopedFeatureListInit,
      public content::RenderViewHostTestHarness {
 public:
  BindingsMessagePortConnectorTest()
      : content::RenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    ON_CALL(client_, GetAllBindings()).WillByDefault([]() {
      return std::vector<BindingsMessagePortConnector::Client::ApiBinding>{
          {"window.__castTestBinding = true;"}};
    });
    connector_ = std::make_unique<TestBindingsMessagePortConnector>(
        web_contents(), client_);
    connector_->ConnectToBindingsService();
  }

  void TearDown() override {
    connector_.reset();
    content::RenderViewHostTestHarness::TearDown();
  }

 protected:
  explicit BindingsMessagePortConnectorTest(
      const base::Feature& disabled_feature)
      : ScopedFeatureListInit(disabled_feature),
        content::RenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  BindingsMessagePortConnectorTest(const base::Feature& enabled_feature,
                                   const base::FieldTrialParams& params)
      : ScopedFeatureListInit(enabled_feature, params),
        content::RenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  NiceMock<MockClient> client_;
  std::unique_ptr<TestBindingsMessagePortConnector> connector_;
};

class BindingsMessagePortConnectorFeatureDisabledTest
    : public BindingsMessagePortConnectorTest {
 public:
  BindingsMessagePortConnectorFeatureDisabledTest()
      : BindingsMessagePortConnectorTest(kConnectBindingsAfterDocumentLoad) {}
};

class BindingsMessagePortConnectorCustomTimeoutTest
    : public BindingsMessagePortConnectorTest {
 public:
  BindingsMessagePortConnectorCustomTimeoutTest()
      : BindingsMessagePortConnectorTest(
            kConnectBindingsAfterDocumentLoad,
            {{kConnectBindingsLoadTimeout.name, "5s"}}) {}
};

class BindingsMessagePortConnectorZeroTimeoutTest
    : public BindingsMessagePortConnectorTest {
 public:
  BindingsMessagePortConnectorZeroTimeoutTest()
      : BindingsMessagePortConnectorTest(
            kConnectBindingsAfterDocumentLoad,
            {{kConnectBindingsLoadTimeout.name, "0ms"}}) {}
};

TEST_F(BindingsMessagePortConnectorTest, ConnectsAfterDocumentOnLoadCompleted) {
  base::HistogramTester histogram_tester;
  const GURL url("https://www.example.com/receiver.html");
  auto nav =
      content::NavigationSimulator::CreateBrowserInitiated(url, web_contents());
  nav->SetKeepLoading(true);
  nav->Commit();
  const content::GlobalRenderFrameHostId committed_rfh_id =
      nav->GetFinalRenderFrameHost()->GetGlobalId();

  // Must not connect immediately at navigation commit.
  EXPECT_TRUE(connector_->posted_messages().empty());
  EXPECT_TRUE(connector_->HasPendingConnectionForTesting());
  EXPECT_TRUE(connector_->IsConnectTimerRunningForTesting());

  // Still waiting before timeout elapses.
  task_environment()->FastForwardBy(base::Seconds(5));
  EXPECT_TRUE(connector_->posted_messages().empty());

  // Completing the primary main document load triggers connection once.
  nav->StopLoading();
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, committed_rfh_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, url);
  const std::string token = ExpectConnectMessageAndExtractToken(
      connector_->posted_messages()[0].message);
  ASSERT_FALSE(token.empty());
  ASSERT_EQ(connector_->posted_messages()[0].ports.size(), 1u);
  EXPECT_TRUE(connector_->posted_messages()[0].ports[0].IsValid());
  EXPECT_FALSE(connector_->HasPendingConnectionForTesting());
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());

  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kDocumentLoad, 1);
  histogram_tester.ExpectUniqueTimeSample(kDelayHistogram, base::Seconds(5), 1);

  // Safety timer must have been cancelled; advancing past timeout does not
  // double-send.
  task_environment()->FastForwardBy(base::Seconds(30));
  EXPECT_EQ(connector_->posted_messages().size(), 1u);

  // Verify end-to-end control port routing to Client::Connect().
  DummyMessageReceiver dummy_receiver;
  auto& control_port = connector_->posted_messages()[0].ports[0];
  control_port.SetReceiver(&dummy_receiver,
                           base::SequencedTaskRunner::GetCurrentDefault());
  auto [app_port, service_port] = blink::WebMessagePort::CreatePair();
  base::RunLoop connect_loop;
  EXPECT_CALL(client_, Connect("test_port", _))
      .WillOnce([&](const std::string& /*port_name*/,
                    std::unique_ptr<cast_api_bindings::MessagePort> port) {
        EXPECT_TRUE(port);
        connect_loop.Quit();
      });
  base::DictValue port_request;
  port_request.Set("portId", "test_port");
  port_request.Set("token", token);
  std::string port_request_json;
  ASSERT_TRUE(base::JSONWriter::Write(port_request, &port_request_json));
  EXPECT_TRUE(control_port.PostMessage(blink::WebMessagePort::Message(
      base::UTF8ToUTF16(port_request_json), std::move(service_port))));
  connect_loop.Run();
  control_port.ClearReceiver();
}

TEST_F(BindingsMessagePortConnectorTest,
       ConnectsOnSafetyTimeoutAndDoesNotDoubleSend) {
  base::HistogramTester histogram_tester;
  const GURL url("https://www.example.com/slow_pixel.html");
  auto nav =
      content::NavigationSimulator::CreateBrowserInitiated(url, web_contents());
  nav->SetKeepLoading(true);
  nav->Commit();
  const content::GlobalRenderFrameHostId committed_rfh_id =
      nav->GetFinalRenderFrameHost()->GetGlobalId();

  EXPECT_TRUE(connector_->posted_messages().empty());

  // Still pending just before the default 12-second timeout.
  task_environment()->FastForwardBy(base::Seconds(11));
  EXPECT_TRUE(connector_->posted_messages().empty());

  // Timeout fires and posts `cast.master.connect` once.
  task_environment()->FastForwardBy(base::Seconds(1));
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, committed_rfh_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, url);
  ExpectConnectMessageAndExtractToken(connector_->posted_messages()[0].message);
  EXPECT_FALSE(connector_->HasPendingConnectionForTesting());
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());

  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kTimeout, 1);
  histogram_tester.ExpectUniqueTimeSample(kDelayHistogram, base::Seconds(12),
                                          1);

  // A subsequent late DocumentOnLoadCompleted must not double-send.
  nav->StopLoading();
  EXPECT_EQ(connector_->posted_messages().size(), 1u);
}

TEST_F(BindingsMessagePortConnectorCustomTimeoutTest,
       RespectsConfiguredLoadTimeoutParam) {
  base::HistogramTester histogram_tester;
  const GURL url("https://www.example.com/custom_timeout.html");
  auto nav =
      content::NavigationSimulator::CreateBrowserInitiated(url, web_contents());
  nav->SetKeepLoading(true);
  nav->Commit();
  const content::GlobalRenderFrameHostId committed_rfh_id =
      nav->GetFinalRenderFrameHost()->GetGlobalId();

  task_environment()->FastForwardBy(base::Seconds(4));
  EXPECT_TRUE(connector_->posted_messages().empty());

  task_environment()->FastForwardBy(base::Seconds(1));
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, committed_rfh_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, url);

  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kTimeout, 1);
  histogram_tester.ExpectUniqueTimeSample(kDelayHistogram, base::Seconds(5), 1);
}

TEST_F(BindingsMessagePortConnectorZeroTimeoutTest,
       ZeroLoadTimeoutConnectsImmediatelyOnCommit) {
  base::HistogramTester histogram_tester;
  const GURL url("https://www.example.com/zero_timeout.html");
  auto nav =
      content::NavigationSimulator::CreateBrowserInitiated(url, web_contents());
  nav->SetKeepLoading(true);
  nav->Commit();
  const content::GlobalRenderFrameHostId committed_rfh_id =
      nav->GetFinalRenderFrameHost()->GetGlobalId();

  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, committed_rfh_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, url);
  EXPECT_FALSE(connector_->HasPendingConnectionForTesting());
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());

  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kTimeout, 1);
  histogram_tester.ExpectUniqueTimeSample(kDelayHistogram, base::TimeDelta(),
                                          1);

  nav->StopLoading();
  EXPECT_EQ(connector_->posted_messages().size(), 1u);
}

TEST_F(BindingsMessagePortConnectorTest,
       ClientSideRedirectIgnoresStaleLoadCompletionAndConnectsSecondDocument) {
  base::HistogramTester histogram_tester;
  const GURL url1("https://www.example.com/");
  const GURL url2("https://www.example.com/app/start.html");

  auto nav1 = content::NavigationSimulator::CreateBrowserInitiated(
      url1, web_contents());
  nav1->SetKeepLoading(true);
  nav1->Commit();
  EXPECT_TRUE(connector_->posted_messages().empty());

  // Receiver initiates a client-side redirect before doc #1 finishes loading.
  auto nav2 =
      content::NavigationSimulator::CreateRendererInitiated(url2, main_rfh());
  nav2->SetKeepLoading(true);
  nav2->Start();

  // Stale load completion while nav2 is in flight (before doc #1's commit
  // deadline) must not connect doc #1.
  nav1->StopLoading();
  task_environment()->FastForwardBy(base::Seconds(5));
  EXPECT_TRUE(connector_->posted_messages().empty());

  // Committing doc #2 arms a fresh load wait for doc #2.
  nav2->Commit();
  const content::GlobalRenderFrameHostId doc2_rfh_id =
      nav2->GetFinalRenderFrameHost()->GetGlobalId();
  EXPECT_TRUE(connector_->posted_messages().empty());

  // Completing doc #2 connects bindings to doc #2.
  nav2->StopLoading();
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, doc2_rfh_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, url2);
  ExpectConnectMessageAndExtractToken(connector_->posted_messages()[0].message);
  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kDocumentLoad, 1);
}

TEST_F(BindingsMessagePortConnectorTest,
       ClientSideRedirectIgnoresStaleAbortedLoadAndConnectsSecondDocument) {
  base::HistogramTester histogram_tester;
  const GURL url1("https://www.example.com/");
  const GURL url2("https://www.example.com/app/start.html");

  auto nav1 = content::NavigationSimulator::CreateBrowserInitiated(
      url1, web_contents());
  nav1->SetKeepLoading(true);
  nav1->Commit();

  auto nav2 =
      content::NavigationSimulator::CreateRendererInitiated(url2, main_rfh());
  nav2->SetKeepLoading(true);
  nav2->Start();

  // Starting nav2 often aborts doc #1's load with ERR_ABORTED before nav2
  // commits; this must not connect doc #1 or swallow doc #2's connection.
  content::WebContentsTester::For(web_contents())
      ->TestDidFailLoadWithError(url1, net::ERR_ABORTED);
  EXPECT_TRUE(connector_->posted_messages().empty());

  nav2->Commit();
  const content::GlobalRenderFrameHostId doc2_rfh_id =
      nav2->GetFinalRenderFrameHost()->GetGlobalId();
  EXPECT_TRUE(connector_->posted_messages().empty());

  nav2->StopLoading();
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, doc2_rfh_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, url2);
  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kDocumentLoad, 1);
}

TEST_F(BindingsMessagePortConnectorTest,
       AbortedRedirectResumesConnectingFirstDocument) {
  base::HistogramTester histogram_tester;
  const GURL url1("https://www.example.com/");
  const GURL url2("https://www.example.com/cancelled.html");

  auto nav1 = content::NavigationSimulator::CreateBrowserInitiated(
      url1, web_contents());
  nav1->SetKeepLoading(true);
  nav1->Commit();
  const content::GlobalRenderFrameHostId doc1_rfh_id =
      nav1->GetFinalRenderFrameHost()->GetGlobalId();

  auto nav2 =
      content::NavigationSimulator::CreateRendererInitiated(url2, main_rfh());
  nav2->Start();

  // Doc #1 finishes loading while uncommitted nav2 is in flight.
  nav1->StopLoading();
  EXPECT_TRUE(connector_->posted_messages().empty());

  // nav2 aborts without committing; doc #1 is still active and already loaded,
  // so it connects immediately.
  nav2->Fail(net::ERR_ABORTED);
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, doc1_rfh_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, url1);
  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kDocumentLoad, 1);
}

TEST_F(BindingsMessagePortConnectorTest,
       UncommittedNavigationPreservesSingleCommitDeadline) {
  base::HistogramTester histogram_tester;
  const GURL url1("https://www.example.com/");
  const GURL url2("https://www.example.com/no_content.html");

  auto nav1 = content::NavigationSimulator::CreateBrowserInitiated(
      url1, web_contents());
  nav1->SetKeepLoading(true);
  nav1->Commit();
  const content::GlobalRenderFrameHostId doc1_rfh_id =
      nav1->GetFinalRenderFrameHost()->GetGlobalId();

  // 5s elapse while doc #1 is still loading.
  task_environment()->FastForwardBy(base::Seconds(5));
  EXPECT_TRUE(connector_->posted_messages().empty());

  // Starting nav2 keeps the commit-based safety timer running while nav2 is in
  // flight.
  auto nav2 =
      content::NavigationSimulator::CreateRendererInitiated(url2, main_rfh());
  nav2->Start();
  EXPECT_TRUE(connector_->IsConnectTimerRunningForTesting());

  // 4s more elapse (9s total since doc #1 commit) before nav2 fails without
  // committing.
  task_environment()->FastForwardBy(base::Seconds(4));
  nav2->Fail(net::ERR_ABORTED);
  EXPECT_TRUE(connector_->posted_messages().empty());
  EXPECT_TRUE(connector_->IsConnectTimerRunningForTesting());

  // Remaining deadline from doc #1's commit is 3s (12s - 9s), NOT a fresh 12s.
  task_environment()->FastForwardBy(base::Seconds(2));
  EXPECT_TRUE(connector_->posted_messages().empty());

  task_environment()->FastForwardBy(base::Seconds(1));
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, doc1_rfh_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, url1);
  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kTimeout, 1);
  histogram_tester.ExpectUniqueTimeSample(kDelayHistogram, base::Seconds(12),
                                          1);
}

TEST_F(BindingsMessagePortConnectorTest,
       SlowInFlightNavigationDoesNotDelayCommitDeadline) {
  base::HistogramTester histogram_tester;
  const GURL url1("https://www.example.com/");
  const GURL url2("https://www.example.com/slow_cancelled.html");

  auto nav1 = content::NavigationSimulator::CreateBrowserInitiated(
      url1, web_contents());
  nav1->SetKeepLoading(true);
  nav1->Commit();
  const content::GlobalRenderFrameHostId doc1_rfh_id =
      nav1->GetFinalRenderFrameHost()->GetGlobalId();

  auto nav2 =
      content::NavigationSimulator::CreateRendererInitiated(url2, main_rfh());
  nav2->Start();

  // Still pending just before the 12s commit deadline.
  task_environment()->FastForwardBy(base::Seconds(11));
  EXPECT_TRUE(connector_->posted_messages().empty());

  // Reaching the 12s commit deadline connects doc #1 even while slow nav2 is
  // still in flight, so a hung/204/download navigation cannot starve doc #1.
  task_environment()->FastForwardBy(base::Seconds(1));
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, doc1_rfh_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, url1);
  EXPECT_FALSE(connector_->HasPendingConnectionForTesting());
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());
  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kTimeout, 1);
  histogram_tester.ExpectUniqueTimeSample(kDelayHistogram, base::Seconds(12),
                                          1);

  // When nav2 later fails without committing, doc #1 is already connected so
  // nothing is double-sent.
  task_environment()->FastForwardBy(base::Seconds(8));
  nav2->Fail(net::ERR_ABORTED);
  EXPECT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());
}

TEST_F(BindingsMessagePortConnectorTest,
       SlowNavigationCommitAfterTimeoutRevokesPriorPortAndConnectsNewDocument) {
  const GURL url1("https://first.test/");
  const GURL url2("https://second.example/slow.html");

  auto nav1 = content::NavigationSimulator::CreateBrowserInitiated(
      url1, web_contents());
  nav1->SetKeepLoading(true);
  nav1->Commit();

  auto nav2 =
      content::NavigationSimulator::CreateRendererInitiated(url2, main_rfh());
  nav2->SetKeepLoading(true);
  nav2->Start();

  // Doc #1 times out and connects at 12s while nav2 is still in flight.
  task_environment()->FastForwardBy(base::Seconds(12));
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  DummyMessageReceiver receiver1;
  blink::WebMessagePort control_port1 =
      std::move(connector_->posted_messages()[0].ports[0]);
  control_port1.SetReceiver(&receiver1,
                            base::SequencedTaskRunner::GetCurrentDefault());

  // When nav2 eventually commits, Reset() revokes doc #1's control port and
  // arms a fresh pending connection for doc #2.
  nav2->Commit();
  const content::GlobalRenderFrameHostId doc2_rfh_id =
      nav2->GetFinalRenderFrameHost()->GetGlobalId();
  receiver1.WaitForPipeError();
  EXPECT_FALSE(control_port1.CanPostMessage());
  EXPECT_EQ(connector_->posted_messages().size(), 1u);

  nav2->StopLoading();
  ASSERT_EQ(connector_->posted_messages().size(), 2u);
  EXPECT_EQ(connector_->posted_messages()[1].target_rfh_id, doc2_rfh_id);
  EXPECT_EQ(connector_->posted_messages()[1].target_url, url2);
  control_port1.ClearReceiver();
}

TEST_F(BindingsMessagePortConnectorTest,
       ReadyToCommitStopsTimeoutSoPendingCommitDoesNotReceiveStaleConnect) {
  base::HistogramTester histogram_tester;
  const GURL url1("https://www.example.com/first.html");
  const GURL url2("https://www.example.com/second.html");

  auto nav1 = content::NavigationSimulator::CreateBrowserInitiated(
      url1, web_contents());
  nav1->SetKeepLoading(true);
  nav1->Commit();
  EXPECT_TRUE(connector_->IsConnectTimerRunningForTesting());

  // Advance close to the 12s deadline, then move nav2 to ReadyToCommit: the
  // safety timer must stop so postMessage cannot race behind CommitNavigation
  // on a reused RenderFrameHost.
  task_environment()->FastForwardBy(base::Seconds(11));
  auto nav2 = content::NavigationSimulator::CreateBrowserInitiated(
      url2, web_contents());
  nav2->SetKeepLoading(true);
  nav2->ReadyToCommit();
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());

  // Advancing well past doc #1's commit deadline while nav2 is pending commit
  // must not post a connect message.
  task_environment()->FastForwardBy(base::Seconds(10));
  EXPECT_TRUE(connector_->posted_messages().empty());

  nav2->Commit();
  const content::GlobalRenderFrameHostId doc2_rfh_id =
      nav2->GetFinalRenderFrameHost()->GetGlobalId();
  EXPECT_TRUE(connector_->posted_messages().empty());
  EXPECT_TRUE(connector_->IsConnectTimerRunningForTesting());

  nav2->StopLoading();
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, doc2_rfh_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, url2);
  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kDocumentLoad, 1);
}

TEST_F(BindingsMessagePortConnectorTest,
       AbortCommitResumesCommitDeadlineOrConnectsImmediatelyIfExpired) {
  base::HistogramTester histogram_tester;
  const GURL url1("https://www.example.com/surviving.html");
  const GURL url2("https://www.example.com/aborted_early.html");
  const GURL url3("https://www.example.com/aborted_late.html");

  auto nav1 = content::NavigationSimulator::CreateBrowserInitiated(
      url1, web_contents());
  nav1->SetKeepLoading(true);
  nav1->Commit();
  const content::GlobalRenderFrameHostId doc1_rfh_id =
      nav1->GetFinalRenderFrameHost()->GetGlobalId();

  // At t=5s, nav2 reaches ReadyToCommit and pauses the timer.
  task_environment()->FastForwardBy(base::Seconds(5));
  auto nav2 = content::NavigationSimulator::CreateBrowserInitiated(
      url2, web_contents());
  nav2->ReadyToCommit();
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());

  // At t=9s, nav2 aborts commit; timer resumes against the original 12s
  // deadline (3s remaining).
  task_environment()->FastForwardBy(base::Seconds(4));
  nav2->AbortCommit();
  EXPECT_TRUE(connector_->posted_messages().empty());
  EXPECT_TRUE(connector_->IsConnectTimerRunningForTesting());

  // At t=11s (1s before deadline), nav3 reaches ReadyToCommit and pauses again.
  task_environment()->FastForwardBy(base::Seconds(2));
  EXPECT_TRUE(connector_->posted_messages().empty());
  auto nav3 = content::NavigationSimulator::CreateBrowserInitiated(
      url3, web_contents());
  nav3->ReadyToCommit();
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());

  // Advance to t=16s (past the 12s deadline) while nav3 is pending commit.
  task_environment()->FastForwardBy(base::Seconds(5));
  EXPECT_TRUE(connector_->posted_messages().empty());

  // When nav3 aborts commit, doc #1's commit deadline has already elapsed so
  // it connects immediately as kTimeout.
  nav3->AbortCommit();
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, doc1_rfh_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, url1);
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());
  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kTimeout, 1);
  histogram_tester.ExpectUniqueTimeSample(kDelayHistogram, base::Seconds(16),
                                          1);
}

TEST_F(BindingsMessagePortConnectorTest,
       DidFinishLoadConnectsImmediatelyWhenNoNavigationInFlight) {
  base::HistogramTester histogram_tester;
  const GURL url("https://www.example.com/finish_load_only.html");
  auto nav =
      content::NavigationSimulator::CreateBrowserInitiated(url, web_contents());
  nav->SetKeepLoading(true);
  nav->Commit();
  const content::GlobalRenderFrameHostId committed_rfh_id =
      nav->GetFinalRenderFrameHost()->GetGlobalId();
  EXPECT_TRUE(connector_->posted_messages().empty());

  content::WebContentsTester::For(web_contents())->TestDidFinishLoad(url);
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, committed_rfh_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, url);
  EXPECT_FALSE(connector_->HasPendingConnectionForTesting());
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());
  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kDidFinishLoad, 1);

  // Subsequent onload or timeout must not double-send.
  nav->StopLoading();
  task_environment()->FastForwardBy(base::Seconds(30));
  EXPECT_EQ(connector_->posted_messages().size(), 1u);
}

TEST_F(BindingsMessagePortConnectorTest,
       DidFinishLoadDuringInFlightNavigationRememberedOnAbort) {
  base::HistogramTester histogram_tester;
  const GURL url1("https://www.example.com/");
  const GURL url2("https://www.example.com/aborted.html");

  auto nav1 = content::NavigationSimulator::CreateBrowserInitiated(
      url1, web_contents());
  nav1->SetKeepLoading(true);
  nav1->Commit();
  const content::GlobalRenderFrameHostId doc1_rfh_id =
      nav1->GetFinalRenderFrameHost()->GetGlobalId();

  auto nav2 =
      content::NavigationSimulator::CreateRendererInitiated(url2, main_rfh());
  nav2->Start();

  // Simulate Blink aborting doc #1's parser when nav2 starts:
  // DocumentOnLoadCompleted never fires, only DidFinishLoad fires once
  // remaining subresources complete.
  content::WebContentsTester::For(web_contents())->TestDidFinishLoad(url1);
  EXPECT_TRUE(connector_->posted_messages().empty());

  // When nav2 aborts without committing, the remembered DidFinishLoad connects
  // doc #1 immediately instead of waiting for the safety timeout.
  nav2->Fail(net::ERR_ABORTED);
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, doc1_rfh_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, url1);
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());
  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kDidFinishLoad, 1);
}

TEST_F(BindingsMessagePortConnectorTest,
       DidFailLoadErrAbortedDuringInFlightNavigationRememberedOnAbort) {
  base::HistogramTester histogram_tester;
  const GURL url1("https://www.example.com/");
  const GURL url2("https://www.example.com/aborted.html");

  auto nav1 = content::NavigationSimulator::CreateBrowserInitiated(
      url1, web_contents());
  nav1->SetKeepLoading(true);
  nav1->Commit();
  const content::GlobalRenderFrameHostId doc1_rfh_id =
      nav1->GetFinalRenderFrameHost()->GetGlobalId();

  auto nav2 =
      content::NavigationSimulator::CreateRendererInitiated(url2, main_rfh());
  nav2->Start();

  // ERR_ABORTED arrives for doc #1 while nav2 is in flight; must be remembered
  // without connecting prematurely.
  content::WebContentsTester::For(web_contents())
      ->TestDidFailLoadWithError(url1, net::ERR_ABORTED);
  EXPECT_TRUE(connector_->posted_messages().empty());

  // When nav2 aborts without committing, the remembered ERR_ABORTED connects
  // doc #1 immediately.
  nav2->Fail(net::ERR_ABORTED);
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, doc1_rfh_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, url1);
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());
  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kAbortedLoad, 1);
}

TEST_F(BindingsMessagePortConnectorTest,
       OlderCommittedNavigationDeferredWhileNewerNavigationIsActive) {
  base::HistogramTester histogram_tester;
  const GURL url1("https://www.example.com/first.html");
  const GURL url2("https://www.example.com/second.html");

  // Start nav1 and advance it to ReadyToCommit (scripts injected).
  auto nav1 = content::NavigationSimulator::CreateBrowserInitiated(
      url1, web_contents());
  nav1->SetKeepLoading(true);
  nav1->ReadyToCommit();

  // Start a newer navigation nav2 before nav1 finishes committing, so
  // active_navigation_ switches to nav2.
  auto nav2 = content::NavigationSimulator::CreateBrowserInitiated(
      url2, web_contents());
  nav2->SetKeepLoading(true);
  nav2->Start();

  // nav1 commits while nav2 is active: tracks doc #1 and arms its commit-based
  // safety timer, while deferring immediate load-signal connection until nav2
  // finishes.
  nav1->Commit();
  const content::GlobalRenderFrameHostId doc1_rfh_id =
      nav1->GetFinalRenderFrameHost()->GetGlobalId();
  EXPECT_TRUE(connector_->posted_messages().empty());
  EXPECT_TRUE(connector_->HasPendingConnectionForTesting());
  EXPECT_TRUE(connector_->IsConnectTimerRunningForTesting());

  // nav1 finishes loading while nav2 is still active -> remembered, not posted.
  nav1->StopLoading();
  EXPECT_TRUE(connector_->posted_messages().empty());

  // nav2 fails without committing -> doc #1 connects immediately.
  nav2->Fail(net::ERR_ABORTED);
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, doc1_rfh_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, url1);
  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kDocumentLoad, 1);
}

TEST_F(BindingsMessagePortConnectorTest,
       OlderUncommittedNavigationDoesNotResumeWhileNewerNavigationIsActive) {
  const GURL url0("https://www.example.com/initial.html");
  const GURL url1("https://www.example.com/first_cancelled.html");
  const GURL url2("https://www.example.com/second.html");

  // Commit initial document and keep it loading.
  auto nav0 = content::NavigationSimulator::CreateBrowserInitiated(
      url0, web_contents());
  nav0->SetKeepLoading(true);
  nav0->Commit();

  // Start nav1 to ReadyToCommit, then start nav2 so both nav1 and nav2 are in
  // flight concurrently.
  auto nav1 = content::NavigationSimulator::CreateBrowserInitiated(
      url1, web_contents());
  nav1->ReadyToCommit();

  auto nav2 = content::NavigationSimulator::CreateBrowserInitiated(
      url2, web_contents());
  nav2->SetKeepLoading(true);
  nav2->Start();

  // Doc #0 finishes loading while both nav1 and nav2 are in flight.
  nav0->StopLoading();
  EXPECT_TRUE(connector_->posted_messages().empty());

  // nav1 fails without committing while nav2 is still active: must NOT flush
  // doc #0's latched load signal while nav2 is in flight.
  nav1->AbortCommit();
  EXPECT_TRUE(connector_->posted_messages().empty());

  // nav2 commits and finishes loading -> connects doc #2 only.
  nav2->Commit();
  const content::GlobalRenderFrameHostId doc2_rfh_id =
      nav2->GetFinalRenderFrameHost()->GetGlobalId();
  nav2->StopLoading();
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, doc2_rfh_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, url2);
}

TEST_F(
    BindingsMessagePortConnectorTest,
    NewerNavigationAbortWhileOlderPendingCommitDoesNotConnectDepartingDocument) {
  base::HistogramTester histogram_tester;
  const GURL url0("https://www.example.com/initial.html");
  const GURL url1("https://www.example.com/pending_commit.html");
  const GURL url2("https://www.example.com/aborted_newer.html");

  auto nav0 = content::NavigationSimulator::CreateBrowserInitiated(
      url0, web_contents());
  nav0->SetKeepLoading(true);
  nav0->Commit();

  // Advance nav1 to ReadyToCommit, then start a concurrent newer nav2 while
  // nav1 is still pending commit.
  auto nav1 = content::NavigationSimulator::CreateBrowserInitiated(
      url1, web_contents());
  nav1->SetKeepLoading(true);
  nav1->ReadyToCommit();

  nav0->StopLoading();
  EXPECT_TRUE(connector_->posted_messages().empty());

  auto nav2 = content::NavigationSimulator::CreateBrowserInitiated(
      url2, web_contents());
  nav2->Start();

  // Aborting the newer nav2 must NOT flush doc #0's latched load signal while
  // nav1 is still pending commit.
  nav2->Fail(net::ERR_ABORTED);
  EXPECT_TRUE(connector_->posted_messages().empty());

  // Committing and completing nav1 connects doc #1 only.
  nav1->Commit();
  const content::GlobalRenderFrameHostId doc1_rfh_id =
      nav1->GetFinalRenderFrameHost()->GetGlobalId();
  EXPECT_TRUE(connector_->posted_messages().empty());

  nav1->StopLoading();
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, doc1_rfh_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, url1);
  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kDocumentLoad, 1);
}

TEST_F(BindingsMessagePortConnectorTest,
       DidFailLoadErrAbortedConnectsImmediatelyAndCancelsTimer) {
  base::HistogramTester histogram_tester;
  const GURL media_url("https://www.example.com/stream.mp4");
  auto nav = content::NavigationSimulator::CreateBrowserInitiated(
      media_url, web_contents());
  nav->SetKeepLoading(true);
  nav->Commit();
  const content::GlobalRenderFrameHostId media_rfh_id =
      nav->GetFinalRenderFrameHost()->GetGlobalId();
  EXPECT_TRUE(connector_->posted_messages().empty());

  // Direct media URL flinging cancels the main-frame load with ERR_ABORTED.
  content::WebContentsTester::For(web_contents())
      ->TestDidFailLoadWithError(media_url, net::ERR_ABORTED);
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, media_rfh_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, media_url);
  ExpectConnectMessageAndExtractToken(connector_->posted_messages()[0].message);
  EXPECT_FALSE(connector_->HasPendingConnectionForTesting());
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());

  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kAbortedLoad, 1);

  // Neither the safety timer nor a later load event should double-send.
  task_environment()->FastForwardBy(base::Seconds(30));
  nav->StopLoading();
  EXPECT_EQ(connector_->posted_messages().size(), 1u);
}

TEST_F(BindingsMessagePortConnectorTest,
       DidFailLoadNonAbortedConnectsImmediatelyAsFailedLoad) {
  base::HistogramTester histogram_tester;
  const GURL url("https://www.example.com/partial.html");
  auto nav =
      content::NavigationSimulator::CreateBrowserInitiated(url, web_contents());
  nav->SetKeepLoading(true);
  nav->Commit();
  const content::GlobalRenderFrameHostId committed_rfh_id =
      nav->GetFinalRenderFrameHost()->GetGlobalId();

  // Mid-body load errors (e.g., ERR_CONTENT_LENGTH_MISMATCH) stop the Blink
  // parser without firing DocumentOnLoadCompleted or DidFinishLoad, so they
  // must connect immediately as kFailedLoad instead of stalling for kTimeout.
  content::WebContentsTester::For(web_contents())
      ->TestDidFailLoadWithError(url, net::ERR_CONTENT_LENGTH_MISMATCH);
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, committed_rfh_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, url);
  EXPECT_FALSE(connector_->HasPendingConnectionForTesting());
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());
  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kFailedLoad, 1);

  // Subsequent timeout or StopLoading must not double-send.
  task_environment()->FastForwardBy(base::Seconds(30));
  nav->StopLoading();
  EXPECT_EQ(connector_->posted_messages().size(), 1u);
}

TEST_F(BindingsMessagePortConnectorTest,
       DidFailLoadNonAbortedDuringInFlightNavigationRememberedOnAbort) {
  base::HistogramTester histogram_tester;
  const GURL url1("https://www.example.com/partial.html");
  const GURL url2("https://www.example.com/aborted.html");

  auto nav1 = content::NavigationSimulator::CreateBrowserInitiated(
      url1, web_contents());
  nav1->SetKeepLoading(true);
  nav1->Commit();
  const content::GlobalRenderFrameHostId doc1_rfh_id =
      nav1->GetFinalRenderFrameHost()->GetGlobalId();

  auto nav2 =
      content::NavigationSimulator::CreateRendererInitiated(url2, main_rfh());
  nav2->Start();

  content::WebContentsTester::For(web_contents())
      ->TestDidFailLoadWithError(url1, net::ERR_CONNECTION_RESET);
  EXPECT_TRUE(connector_->posted_messages().empty());

  nav2->Fail(net::ERR_ABORTED);
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, doc1_rfh_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, url1);
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());
  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kFailedLoad, 1);
}

TEST_F(BindingsMessagePortConnectorTest,
       ErrorPageAndUncommittedNavigationDoNotConnect) {
  const GURL missing_url("https://www.example.com/missing");
  const size_t injections_before_error = connector_->injected_scripts().size();
  // Navigation that commits an error page must never inject scripts or connect
  // bindings.
  auto failed_nav = content::NavigationSimulator::CreateBrowserInitiated(
      missing_url, web_contents());
  failed_nav->Fail(net::ERR_NAME_NOT_RESOLVED);
  failed_nav->CommitErrorPage();

  EXPECT_EQ(connector_->injected_scripts().size(), injections_before_error);
  EXPECT_FALSE(connector_->HasPendingConnectionForTesting());
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());

  // Load completion and ERR_ABORTED events on the error page must not connect.
  content::WebContentsTester::For(web_contents())
      ->TestDidFinishLoad(missing_url);
  content::WebContentsTester::For(web_contents())
      ->TestDidFailLoadWithError(missing_url, net::ERR_ABORTED);
  static_cast<content::WebContentsObserver*>(connector_.get())
      ->DocumentOnLoadCompletedInPrimaryMainFrame();
  task_environment()->FastForwardBy(base::Seconds(30));
  EXPECT_TRUE(connector_->posted_messages().empty());

  // Uncommitted navigation must not connect bindings.
  auto aborted_nav = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://www.example.com/aborted"), web_contents());
  aborted_nav->Start();
  aborted_nav->Fail(net::ERR_ABORTED);

  EXPECT_FALSE(connector_->HasPendingConnectionForTesting());
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());
  task_environment()->FastForwardBy(base::Seconds(30));
  EXPECT_TRUE(connector_->posted_messages().empty());
}

TEST_F(BindingsMessagePortConnectorTest,
       SubframeNavigationAndLoadDoNotTriggerPrematureConnection) {
  const GURL main_url("https://www.example.com/main.html");
  auto main_nav = content::NavigationSimulator::CreateBrowserInitiated(
      main_url, web_contents());
  main_nav->SetKeepLoading(true);
  main_nav->Commit();
  const content::GlobalRenderFrameHostId main_rfh_id =
      main_nav->GetFinalRenderFrameHost()->GetGlobalId();
  EXPECT_TRUE(connector_->posted_messages().empty());

  // Subframe navigation, full load completion, and ERR_ABORTED must not
  // prematurely connect the main frame.
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("ad_frame");
  auto subframe_nav = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://ads.example.net/frame.html"), subframe);
  subframe_nav->Commit();
  EXPECT_TRUE(connector_->posted_messages().empty());

  static_cast<content::WebContentsObserver*>(connector_.get())
      ->DidFailLoad(subframe_nav->GetFinalRenderFrameHost(),
                    GURL("https://ads.example.net/frame.html"),
                    net::ERR_ABORTED);
  EXPECT_TRUE(connector_->posted_messages().empty());

  // Main frame load completion connects once to the main document.
  main_nav->StopLoading();
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, main_rfh_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, main_url);
}

TEST_F(BindingsMessagePortConnectorTest,
       SameDocumentNavigationDoesNotDisturbPendingConnectionOrDoubleSend) {
  const GURL base_url("https://www.example.com/app.html");
  auto nav = content::NavigationSimulator::CreateBrowserInitiated(
      base_url, web_contents());
  nav->SetKeepLoading(true);
  nav->Commit();
  const content::GlobalRenderFrameHostId rfh_id =
      nav->GetFinalRenderFrameHost()->GetGlobalId();
  EXPECT_TRUE(connector_->posted_messages().empty());

  // Same-document route update before onload must not trigger early connect or
  // lose the pending document state.
  auto same_doc_before = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://www.example.com/app.html#boot"), main_rfh());
  same_doc_before->SetKeepLoading(true);
  same_doc_before->CommitSameDocument();
  EXPECT_TRUE(connector_->posted_messages().empty());

  nav->StopLoading();
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, rfh_id);

  // Same-document navigation after connect must not re-send.
  auto same_doc_after = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://www.example.com/app.html#player"), main_rfh());
  same_doc_after->CommitSameDocument();
  EXPECT_EQ(connector_->posted_messages().size(), 1u);
}

TEST_F(BindingsMessagePortConnectorTest,
       SubsequentNavigationAfterConnectReconnectsNewDocument) {
  const GURL url1("https://www.example.com/first.html");
  const GURL url2("https://www.example.com/second.html");

  auto nav1 = content::NavigationSimulator::CreateBrowserInitiated(
      url1, web_contents());
  nav1->Commit();
  const content::GlobalRenderFrameHostId rfh1_id =
      nav1->GetFinalRenderFrameHost()->GetGlobalId();
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, rfh1_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, url1);

  auto nav2 =
      content::NavigationSimulator::CreateRendererInitiated(url2, main_rfh());
  nav2->SetKeepLoading(true);
  nav2->Commit();
  const content::GlobalRenderFrameHostId rfh2_id =
      nav2->GetFinalRenderFrameHost()->GetGlobalId();
  EXPECT_EQ(connector_->posted_messages().size(), 1u);

  nav2->StopLoading();
  ASSERT_EQ(connector_->posted_messages().size(), 2u);
  EXPECT_EQ(connector_->posted_messages()[1].target_rfh_id, rfh2_id);
  EXPECT_EQ(connector_->posted_messages()[1].target_url, url2);
}

TEST_F(BindingsMessagePortConnectorFeatureDisabledTest,
       ConnectsImmediatelyOnNavigationCommit) {
  base::HistogramTester histogram_tester;
  const GURL url("https://www.example.com/legacy.html");
  auto nav =
      content::NavigationSimulator::CreateBrowserInitiated(url, web_contents());
  nav->SetKeepLoading(true);
  nav->Commit();
  const content::GlobalRenderFrameHostId committed_rfh_id =
      nav->GetFinalRenderFrameHost()->GetGlobalId();

  // With the feature disabled, commit-time posting is restored.
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, committed_rfh_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, url);
  ExpectConnectMessageAndExtractToken(connector_->posted_messages()[0].message);
  EXPECT_FALSE(connector_->HasPendingConnectionForTesting());
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());

  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kFeatureDisabled, 1);
  histogram_tester.ExpectUniqueTimeSample(kDelayHistogram, base::TimeDelta(),
                                          1);

  // Later onload and elapsed time must not double-send.
  nav->StopLoading();
  task_environment()->FastForwardBy(base::Seconds(30));
  EXPECT_EQ(connector_->posted_messages().size(), 1u);
}

TEST_F(BindingsMessagePortConnectorTest,
       WebContentsDestroyedCancelsPendingTimer) {
  const GURL url("https://www.example.com/teardown.html");
  auto nav =
      content::NavigationSimulator::CreateBrowserInitiated(url, web_contents());
  nav->SetKeepLoading(true);
  nav->Commit();

  EXPECT_TRUE(connector_->HasPendingConnectionForTesting());
  EXPECT_TRUE(connector_->IsConnectTimerRunningForTesting());

  DeleteContents();

  // Timer and pending state must be cleared immediately on destruction.
  EXPECT_FALSE(connector_->HasPendingConnectionForTesting());
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());

  task_environment()->FastForwardBy(base::Seconds(30));
  EXPECT_TRUE(connector_->posted_messages().empty());
}

TEST_F(BindingsMessagePortConnectorTest,
       WebContentsDestroyedDuringInFlightNavigationDoesNotPost) {
  const GURL url1("https://www.example.com/first.html");
  const GURL url2("https://www.example.com/second.html");

  auto nav1 = content::NavigationSimulator::CreateBrowserInitiated(
      url1, web_contents());
  nav1->SetKeepLoading(true);
  nav1->Commit();

  // Start nav2 and complete doc #1's load while nav2 is in flight.
  auto nav2 =
      content::NavigationSimulator::CreateRendererInitiated(url2, main_rfh());
  nav2->Start();
  nav1->StopLoading();
  EXPECT_TRUE(connector_->posted_messages().empty());

  // Destroying the WebContents while nav2 is in flight triggers
  // FrameTree::Shutdown() -> RenderFrameDeleted() and
  // DidFinishNavigation(nav2); teardown guards must prevent posting to the
  // deleted frame.
  DeleteContents();
  EXPECT_TRUE(connector_->posted_messages().empty());
  EXPECT_FALSE(connector_->HasPendingConnectionForTesting());
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());
}

TEST_F(BindingsMessagePortConnectorTest,
       RenderProcessGoneCancelsTimerAndAllowsSubsequentReload) {
  const GURL url("https://www.example.com/crash.html");
  auto nav1 =
      content::NavigationSimulator::CreateBrowserInitiated(url, web_contents());
  nav1->SetKeepLoading(true);
  nav1->Commit();

  EXPECT_TRUE(connector_->HasPendingConnectionForTesting());
  EXPECT_TRUE(connector_->IsConnectTimerRunningForTesting());

  // Simulate a real renderer process crash before load completes; timer and
  // pending document must be cleared immediately.
  process()->SimulateCrash();
  EXPECT_FALSE(connector_->HasPendingConnectionForTesting());
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());

  task_environment()->FastForwardBy(base::Seconds(30));
  EXPECT_TRUE(connector_->posted_messages().empty());

  // Reloading afterwards still connects cleanly on document load completion.
  auto nav2 =
      content::NavigationSimulator::CreateBrowserInitiated(url, web_contents());
  nav2->SetKeepLoading(true);
  nav2->Commit();
  const content::GlobalRenderFrameHostId rfh2_id =
      nav2->GetFinalRenderFrameHost()->GetGlobalId();
  EXPECT_TRUE(connector_->posted_messages().empty());

  nav2->StopLoading();
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, rfh2_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, url);
}

TEST_F(BindingsMessagePortConnectorTest,
       BrowserInitiatedNavigationSurvivesRenderProcessGone) {
  const GURL url1("https://first.test/");
  const GURL url2("https://second.example/app.html");

  auto nav1 = content::NavigationSimulator::CreateBrowserInitiated(
      url1, web_contents());
  nav1->SetKeepLoading(true);
  nav1->Commit();
  const size_t injections_before_nav2 = connector_->injected_scripts().size();

  // Start a browser-initiated navigation that has not reached ReadyToCommit.
  auto nav2 = content::NavigationSimulator::CreateBrowserInitiated(
      url2, web_contents());
  nav2->SetKeepLoading(true);
  nav2->Start();

  // Crash the old document's renderer process.
  // PrimaryMainFrameRenderProcessGone must clear the dead document's pending
  // state without clearing active_navigation_, so nav2 still gets script
  // injection at ReadyToCommit.
  process()->SimulateCrash();
  EXPECT_FALSE(connector_->HasPendingConnectionForTesting());
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());

  nav2->Commit();
  const content::GlobalRenderFrameHostId rfh2_id =
      nav2->GetFinalRenderFrameHost()->GetGlobalId();

  ASSERT_EQ(connector_->injected_scripts().size(), injections_before_nav2 + 1);
  EXPECT_EQ(connector_->injected_scripts().back().url, url2);
  EXPECT_EQ(connector_->injected_scripts().back().target_rfh_id, rfh2_id);
  EXPECT_TRUE(connector_->posted_messages().empty());

  nav2->StopLoading();
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, rfh2_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, url2);
}

TEST_F(BindingsMessagePortConnectorTest,
       CrashAbortingReadyToCommitNavigationDoesNotConnectDeadFrame) {
  base::HistogramTester histogram_tester;
  const GURL url1("https://www.example.com/first.html");
  const GURL url2("https://www.example.com/second.html");

  auto nav1 = content::NavigationSimulator::CreateBrowserInitiated(
      url1, web_contents());
  nav1->SetKeepLoading(true);
  nav1->Commit();
  EXPECT_TRUE(connector_->HasPendingConnectionForTesting());

  // Advance a same-origin navigation to ReadyToCommit in the same renderer
  // process, then latch doc #1's load completion while nav2 is pending commit.
  auto nav2 = content::NavigationSimulator::CreateBrowserInitiated(
      url2, web_contents());
  nav2->SetKeepLoading(true);
  nav2->ReadyToCommit();
  ASSERT_EQ(nav2->GetNavigationHandle()->GetRenderFrameHost()->GetProcess(),
            main_rfh()->GetProcess());

  nav1->StopLoading();
  EXPECT_TRUE(connector_->posted_messages().empty());

  // Crashing the renderer process aborts the pending-commit navigation and
  // fires DidFinishNavigation() before RenderFrameDeleted() and
  // PrimaryMainFrameRenderProcessGone(). GetPendingPrimaryMainFrame() must
  // reject the dead frame instead of posting or recording UMA.
  process()->SimulateCrash();
  EXPECT_TRUE(connector_->posted_messages().empty());
  EXPECT_FALSE(connector_->HasPendingConnectionForTesting());
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());
  histogram_tester.ExpectTotalCount(kTriggerHistogram, 0);
  histogram_tester.ExpectTotalCount(kDelayHistogram, 0);

  // Subsequent navigation after the crash still connects cleanly.
  auto nav3 = content::NavigationSimulator::CreateBrowserInitiated(
      url2, web_contents());
  nav3->SetKeepLoading(true);
  nav3->Commit();
  const content::GlobalRenderFrameHostId rfh3_id =
      nav3->GetFinalRenderFrameHost()->GetGlobalId();
  nav3->StopLoading();
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_EQ(connector_->posted_messages()[0].target_rfh_id, rfh3_id);
  EXPECT_EQ(connector_->posted_messages()[0].target_url, url2);
  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kDocumentLoad, 1);
}

TEST_F(BindingsMessagePortConnectorTest,
       ConnectsImmediatelyWhenDocumentAlreadyLoaded) {
  const GURL url("https://www.example.com/already_loaded.html");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             url);
  ASSERT_TRUE(web_contents()->IsDocumentOnLoadCompletedInPrimaryMainFrame());
  ASSERT_EQ(connector_->posted_messages().size(), 1u);

  // Simulate a committed primary main-frame navigation (e.g., prerender
  // activation or synchronous load) targeting a document whose load is already
  // complete.
  base::HistogramTester histogram_tester;
  content::MockNavigationHandle handle(url, main_rfh());
  handle.set_is_in_primary_main_frame(true);
  handle.set_is_same_document(false);
  handle.set_has_committed(true);
  handle.set_is_error_page(false);
  auto* observer = static_cast<content::WebContentsObserver*>(connector_.get());
  observer->DidStartNavigation(&handle);
  observer->DidFinishNavigation(&handle);

  ASSERT_EQ(connector_->posted_messages().size(), 2u);
  EXPECT_EQ(connector_->posted_messages()[1].target_rfh_id,
            main_rfh()->GetGlobalId());
  EXPECT_EQ(connector_->posted_messages()[1].target_url, url);
  ExpectConnectMessageAndExtractToken(connector_->posted_messages()[1].message);
  EXPECT_FALSE(connector_->HasPendingConnectionForTesting());
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());

  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kAlreadyLoaded, 1);
  histogram_tester.ExpectUniqueTimeSample(kDelayHistogram, base::TimeDelta(),
                                          1);
}

TEST_F(BindingsMessagePortConnectorTest,
       BackForwardCacheRestoreDoesNotConnectOrRecordHistogram) {
  const GURL url("https://www.example.com/bfcached.html");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             url);
  ASSERT_TRUE(web_contents()->IsDocumentOnLoadCompletedInPrimaryMainFrame());
  ASSERT_EQ(connector_->posted_messages().size(), 1u);

  base::HistogramTester histogram_tester;
  content::MockNavigationHandle handle(url, main_rfh());
  handle.set_is_in_primary_main_frame(true);
  handle.set_is_same_document(false);
  handle.set_has_committed(true);
  handle.set_is_error_page(false);
  handle.set_is_served_from_bfcache(true);
  auto* observer = static_cast<content::WebContentsObserver*>(connector_.get());
  observer->DidStartNavigation(&handle);
  observer->DidFinishNavigation(&handle);

  EXPECT_EQ(connector_->posted_messages().size(), 1u);
  EXPECT_FALSE(connector_->HasPendingConnectionForTesting());
  EXPECT_FALSE(connector_->IsConnectTimerRunningForTesting());
  histogram_tester.ExpectTotalCount(kTriggerHistogram, 0);
  histogram_tester.ExpectTotalCount(kDelayHistogram, 0);
}

TEST_F(BindingsMessagePortConnectorTest,
       RevokesStaleControlPortOnCommitErrorPageAndCrash) {
  auto post_bind_request = [](blink::WebMessagePort& control_port,
                              std::string_view port_id,
                              std::string_view token) {
    auto [app_port, service_port] = blink::WebMessagePort::CreatePair();
    base::DictValue port_request;
    port_request.Set("portId", port_id);
    port_request.Set("token", token);
    std::string port_request_json;
    EXPECT_TRUE(base::JSONWriter::Write(port_request, &port_request_json));
    control_port.PostMessage(blink::WebMessagePort::Message(
        base::UTF8ToUTF16(port_request_json), std::move(service_port)));
    return std::move(app_port);
  };

  EXPECT_CALL(client_, Connect("stale_after_commit", _)).Times(0);
  EXPECT_CALL(client_, Connect("stale_after_error", _)).Times(0);
  EXPECT_CALL(client_, Connect("stale_after_crash", _)).Times(0);

  DummyMessageReceiver receiver1;
  DummyMessageReceiver receiver2;
  DummyMessageReceiver receiver3;

  // 1. Connect doc #1 and take ownership of its control port.
  const GURL url1("https://first.test/app.html");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             url1);
  ASSERT_EQ(connector_->posted_messages().size(), 1u);
  const std::string token1 = ExpectConnectMessageAndExtractToken(
      connector_->posted_messages()[0].message);
  ASSERT_FALSE(token1.empty());
  blink::WebMessagePort control_port1 =
      std::move(connector_->posted_messages()[0].ports[0]);
  control_port1.SetReceiver(&receiver1,
                            base::SequencedTaskRunner::GetCurrentDefault());

  // 2. Commit doc #2 while keeping it loading; doc #1's control port must be
  // revoked immediately at commit before doc #2 connects.
  const GURL url2("https://second.example/app.html");
  auto nav2 = content::NavigationSimulator::CreateBrowserInitiated(
      url2, web_contents());
  nav2->SetKeepLoading(true);
  nav2->Commit();
  EXPECT_EQ(connector_->posted_messages().size(), 1u);

  blink::WebMessagePort stale_app_port1 =
      post_bind_request(control_port1, "stale_after_commit", token1);
  receiver1.WaitForPipeError();
  EXPECT_FALSE(control_port1.CanPostMessage());

  // Completing doc #2's load issues a fresh working control port.
  nav2->StopLoading();
  ASSERT_EQ(connector_->posted_messages().size(), 2u);
  const std::string token2 = ExpectConnectMessageAndExtractToken(
      connector_->posted_messages()[1].message);
  ASSERT_FALSE(token2.empty());
  EXPECT_NE(token2, token1);
  blink::WebMessagePort control_port2 =
      std::move(connector_->posted_messages()[1].ports[0]);
  control_port2.SetReceiver(&receiver2,
                            base::SequencedTaskRunner::GetCurrentDefault());

  base::RunLoop doc2_connect_loop;
  EXPECT_CALL(client_, Connect("doc2_port", _))
      .WillOnce([&](const std::string& /*port_name*/,
                    std::unique_ptr<cast_api_bindings::MessagePort> port) {
        EXPECT_TRUE(port);
        doc2_connect_loop.Quit();
      });
  blink::WebMessagePort valid_app_port2 =
      post_bind_request(control_port2, "doc2_port", token2);
  doc2_connect_loop.Run();

  // 3. Committing an error page must also revoke doc #2's control port.
  auto err_nav = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://error.example/"), web_contents());
  err_nav->Fail(net::ERR_CONNECTION_REFUSED);
  err_nav->CommitErrorPage();
  EXPECT_EQ(connector_->posted_messages().size(), 2u);

  blink::WebMessagePort stale_app_port2 =
      post_bind_request(control_port2, "stale_after_error", token2);
  receiver2.WaitForPipeError();
  EXPECT_FALSE(control_port2.CanPostMessage());

  // 4. PrimaryMainFrameRenderProcessGone() must revoke an active control port.
  const GURL url3("https://third.example/app.html");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             url3);
  ASSERT_EQ(connector_->posted_messages().size(), 3u);
  const std::string token3 = ExpectConnectMessageAndExtractToken(
      connector_->posted_messages()[2].message);
  ASSERT_FALSE(token3.empty());
  blink::WebMessagePort control_port3 =
      std::move(connector_->posted_messages()[2].ports[0]);
  control_port3.SetReceiver(&receiver3,
                            base::SequencedTaskRunner::GetCurrentDefault());

  process()->SimulateCrash();
  blink::WebMessagePort stale_app_port3 =
      post_bind_request(control_port3, "stale_after_crash", token3);
  receiver3.WaitForPipeError();
  EXPECT_FALSE(control_port3.CanPostMessage());

  control_port3.ClearReceiver();
  control_port2.ClearReceiver();
  control_port1.ClearReceiver();
}

}  // namespace
}  // namespace cast_receiver
