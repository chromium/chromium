// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/test/chromedriver/session.h"

#include <memory>
#include <string>
#include <utility>

#include "base/logging.h"
#include "chrome/test/chromedriver/chrome/status.h"
#include "chrome/test/chromedriver/chrome/stub_chrome.h"
#include "chrome/test/chromedriver/chrome/stub_web_view.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

testing::AssertionResult StatusOk(const Status& status) {
  if (status.IsOk()) {
    return testing::AssertionSuccess();
  } else {
    return testing::AssertionFailure() << status.message();
  }
}

class MockChrome : public StubChrome {
 public:
  MockChrome() : web_view_("1") {
    web_view_.SetupChildView(std::make_unique<StubWebView>("child"));
  }
  ~MockChrome() override = default;

  Status GetWebViewById(const std::string& id, WebView** web_view) override {
    if (id == web_view_.GetId()) {
      *web_view = &web_view_;
      return Status(kOk);
    }
    return Status(kUnknownError);
  }

 private:
  StubWebView web_view_;
};

}  // namespace

TEST(Session, GetTargetWindowNoChrome) {
  Session session("1");
  WebView* web_view;
  ASSERT_EQ(kNoSuchWindow, session.GetTargetWindow(&web_view).code());
}

TEST(Session, GetTargetWindowTargetWindowClosed) {
  std::unique_ptr<Chrome> chrome(new MockChrome());
  Session session("1", std::move(chrome));
  session.window = "2";
  WebView* web_view;
  ASSERT_EQ(kNoSuchWindow, session.GetTargetWindow(&web_view).code());
}

TEST(Session, GetTargetWindowTargetWindowStillOpen) {
  std::unique_ptr<Chrome> chrome(new MockChrome());
  Session session("1", std::move(chrome));
  session.window = "1";
  WebView* web_view = nullptr;
  ASSERT_EQ(kOk, session.GetTargetWindow(&web_view).code());
  ASSERT_TRUE(web_view);
}

TEST(Session, SwitchToParentFrame) {
  std::unique_ptr<Chrome> chrome(new MockChrome());
  Session session("1", std::move(chrome));

  // Initial frame should be top frame.
  ASSERT_EQ(std::string(), session.GetCurrentFrameId());

  // Switching to parent frame should be a no-op.
  session.SwitchToParentFrame();
  ASSERT_EQ(std::string(), session.GetCurrentFrameId());

  session.SwitchToSubFrame("1.1", std::string());
  ASSERT_EQ("1.1", session.GetCurrentFrameId());
  session.SwitchToParentFrame();
  ASSERT_EQ(std::string(), session.GetCurrentFrameId());

  session.SwitchToSubFrame("2.1", std::string());
  ASSERT_EQ("2.1", session.GetCurrentFrameId());
  session.SwitchToSubFrame("2.2", std::string());
  ASSERT_EQ("2.2", session.GetCurrentFrameId());
  session.SwitchToParentFrame();
  ASSERT_EQ("2.1", session.GetCurrentFrameId());
  session.SwitchToParentFrame();
  ASSERT_EQ(std::string(), session.GetCurrentFrameId());
}

TEST(Session, SwitchToTopFrame) {
  std::unique_ptr<Chrome> chrome(new MockChrome());
  Session session("1", std::move(chrome));

  // Initial frame should be top frame.
  ASSERT_EQ(std::string(), session.GetCurrentFrameId());

  // Switching to top frame should be a no-op.
  session.SwitchToTopFrame();
  ASSERT_EQ(std::string(), session.GetCurrentFrameId());

  session.SwitchToSubFrame("3.1", std::string());
  ASSERT_EQ("3.1", session.GetCurrentFrameId());
  session.SwitchToSubFrame("3.2", std::string());
  ASSERT_EQ("3.2", session.GetCurrentFrameId());
  session.SwitchToTopFrame();
  ASSERT_EQ(std::string(), session.GetCurrentFrameId());
}

TEST(Session, SplitChannel1) {
  std::string channel = "/uno/2/tres";
  int connection_id = -15;
  std::string suffix;
  EXPECT_TRUE(
      StatusOk(internal::SplitChannel(&channel, &connection_id, &suffix)));
  EXPECT_EQ("/uno", channel);
  EXPECT_EQ(2, connection_id);
  EXPECT_EQ("/tres", suffix);
}

TEST(Session, SplitChannel2) {
  std::string channel = "/1/dos";
  int connection_id = -15;
  std::string suffix;
  EXPECT_TRUE(
      StatusOk(internal::SplitChannel(&channel, &connection_id, &suffix)));
  EXPECT_EQ("", channel);
  EXPECT_EQ(1, connection_id);
  EXPECT_EQ("/dos", suffix);
}

TEST(Session, SplitChannelNonIntegerConnection) {
  std::string channel = "/uno/dos/tres";
  int connection_id = -15;
  std::string suffix;
  EXPECT_TRUE(
      internal::SplitChannel(&channel, &connection_id, &suffix).IsError());
}

TEST(Session, SplitChannelNoSeparators) {
  std::string channel = "no-separators";
  int connection_id = -15;
  std::string suffix;
  EXPECT_TRUE(
      internal::SplitChannel(&channel, &connection_id, &suffix).IsError());
}

TEST(Session, SplitChannelEmpty) {
  std::string channel = "";
  int connection_id = -15;
  std::string suffix;
  EXPECT_TRUE(
      internal::SplitChannel(&channel, &connection_id, &suffix).IsError());
}
