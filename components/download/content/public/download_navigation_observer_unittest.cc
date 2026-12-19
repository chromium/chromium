// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/download/content/public/download_navigation_observer.h"

#include <memory>

#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "components/download/public/background_service/navigation_monitor.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace download {
namespace {

class MockNavigationMonitor : public NavigationMonitor {
 public:
  MOCK_METHOD(void, SetObserver, (NavigationMonitor::Observer*), (override));
  MOCK_METHOD(void, OnNavigationEvent, (NavigationEvent), (override));
  MOCK_METHOD(bool, IsNavigationInProgress, (), (const, override));
  MOCK_METHOD(void, Configure, (base::TimeDelta, base::TimeDelta), (override));

  base::WeakPtr<NavigationMonitor> GetWeakPtr() override {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtrFactory<MockNavigationMonitor> weak_ptr_factory_{this};
};

class DownloadNavigationObserverTest
    : public content::RenderViewHostTestHarness {
 public:
  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    web_contents()->WasShown();
    navigation_monitor_ =
        std::make_unique<testing::StrictMock<MockNavigationMonitor>>();
    observer_ = std::make_unique<DownloadNavigationObserver>(
        web_contents(), navigation_monitor_.get());
  }

  void TearDown() override {
    observer_.reset();
    navigation_monitor_.reset();
    content::RenderViewHostTestHarness::TearDown();
  }

 protected:
  std::unique_ptr<testing::StrictMock<MockNavigationMonitor>>
      navigation_monitor_;
  std::unique_ptr<DownloadNavigationObserver> observer_;
};

TEST_F(DownloadNavigationObserverTest, BalancedLoadEvents) {
  testing::InSequence seq;
  EXPECT_CALL(*navigation_monitor_,
              OnNavigationEvent(NavigationEvent::START_NAVIGATION));
  EXPECT_CALL(*navigation_monitor_,
              OnNavigationEvent(NavigationEvent::NAVIGATION_COMPLETE));

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://example.com/"), web_contents());
  navigation->SetKeepLoading(true);
  navigation->Commit();

  // Duplicate DidStartLoading while already loading is ignored.
  content::WebContentsTester::For(web_contents())->TestSetIsLoading(true);

  navigation->StopLoading();
  content::WebContentsTester::For(web_contents())->TestSetIsLoading(false);
}

TEST_F(DownloadNavigationObserverTest,
       ObserverDestroyedWhileIdleDoesNotNotify) {
  observer_.reset();
}

TEST_F(DownloadNavigationObserverTest,
       ObserverDestroyedWhileLoadingCompletesNavigation) {
  testing::InSequence seq;
  EXPECT_CALL(*navigation_monitor_,
              OnNavigationEvent(NavigationEvent::START_NAVIGATION));
  EXPECT_CALL(*navigation_monitor_,
              OnNavigationEvent(NavigationEvent::NAVIGATION_COMPLETE));

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://example.com/"), web_contents());
  navigation->SetKeepLoading(true);
  navigation->Commit();
  observer_.reset();
}

TEST_F(DownloadNavigationObserverTest,
       NavigationMonitorDestroyedBeforeObserverDoesNotCrash) {
  EXPECT_CALL(*navigation_monitor_,
              OnNavigationEvent(NavigationEvent::START_NAVIGATION));

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://example.com/"), web_contents());
  navigation->SetKeepLoading(true);
  navigation->Commit();

  navigation_monitor_.reset();
  observer_.reset();
}

TEST_F(DownloadNavigationObserverTest,
       HiddenWebContentsDoesNotReportLoadingUntilVisible) {
  web_contents()->WasHidden();

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://example.com/"), web_contents());
  navigation->SetKeepLoading(true);
  navigation->Commit();
  testing::Mock::VerifyAndClearExpectations(navigation_monitor_.get());

  EXPECT_CALL(*navigation_monitor_,
              OnNavigationEvent(NavigationEvent::START_NAVIGATION));
  web_contents()->WasShown();
  testing::Mock::VerifyAndClearExpectations(navigation_monitor_.get());

  EXPECT_CALL(*navigation_monitor_,
              OnNavigationEvent(NavigationEvent::NAVIGATION_COMPLETE));
  navigation->StopLoading();
}

TEST_F(DownloadNavigationObserverTest,
       HidingLoadingWebContentsCompletesNavigation) {
  EXPECT_CALL(*navigation_monitor_,
              OnNavigationEvent(NavigationEvent::START_NAVIGATION));
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://example.com/"), web_contents());
  navigation->SetKeepLoading(true);
  navigation->Commit();
  testing::Mock::VerifyAndClearExpectations(navigation_monitor_.get());

  EXPECT_CALL(*navigation_monitor_,
              OnNavigationEvent(NavigationEvent::NAVIGATION_COMPLETE));
  web_contents()->WasHidden();
  testing::Mock::VerifyAndClearExpectations(navigation_monitor_.get());

  navigation->StopLoading();
}

TEST_F(DownloadNavigationObserverTest,
       ConstructedWhileAlreadyVisibleAndLoadingReportsStartAndStop) {
  observer_.reset();
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://example.com/"), web_contents());
  navigation->SetKeepLoading(true);
  navigation->Commit();

  EXPECT_CALL(*navigation_monitor_,
              OnNavigationEvent(NavigationEvent::START_NAVIGATION));
  observer_ = std::make_unique<DownloadNavigationObserver>(
      web_contents(), navigation_monitor_.get());
  testing::Mock::VerifyAndClearExpectations(navigation_monitor_.get());

  EXPECT_CALL(*navigation_monitor_,
              OnNavigationEvent(NavigationEvent::NAVIGATION_COMPLETE));
  navigation->StopLoading();
}

}  // namespace
}  // namespace download
