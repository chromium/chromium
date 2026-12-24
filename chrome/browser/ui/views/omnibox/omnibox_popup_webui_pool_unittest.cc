// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_pool.h"

#include <memory>
#include <string_view>

#include "base/memory_coordinator/memory_limit.h"
#include "base/memory_coordinator/test_memory_consumer_registry.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_pool_client.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_pool_host.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "components/omnibox/common/omnibox_features.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

class EmptyFakePoolHost : public OmniboxPopupWebUIPoolHost {
 public:
  explicit EmptyFakePoolHost(OmniboxPopupState kind) : kind_(kind) {}

  // OmniboxPopupWebUIPoolHost:
  OmniboxPopupState GetSharedPopupKind() const override { return kind_; }
  OmniboxPopupWebUIBaseContent* GetWebUIContent() override { return nullptr; }
  bool CanReleaseWebUIContents() override { return false; }
  std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> ReleaseWebUIContents()
      override {
    return nullptr;
  }
  std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>>
  ReleaseWebUIContentsForClose() override {
    return nullptr;
  }
  OmniboxPopupWebUIBaseContent* AdoptWebUIContents(
      std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents)
      override {
    return nullptr;
  }
  views::Widget* GetBrowserWidget() const override { return nullptr; }
  std::string_view GetPopupMetricPrefix() const override {
    return "Omnibox.Popup.WebUI";
  }

 private:
  const OmniboxPopupState kind_;
};

}  // namespace

class OmniboxPopupWebUIPoolTest : public testing::Test {
 protected:
  base::TestMemoryConsumerRegistry memory_consumer_registry_;
  base::test::ScopedFeatureList feature_list_;
};

// The pool listens for memory pressure only with the param.
TEST_F(OmniboxPopupWebUIPoolTest, RegistersForMemoryPressureWithParam) {
  feature_list_.InitAndEnableFeatureWithParameters(
      omnibox::kOmniboxWebUIPopupShareAcrossWindows,
      {{omnibox::kOmniboxWebUIPopupShareDropIdleOnMemoryPressure.name,
        "true"}});
  OmniboxPopupWebUIPool pool;
  EXPECT_EQ(memory_consumer_registry_.size(), 1u);
}

TEST_F(OmniboxPopupWebUIPoolTest, DoesNotRegisterWithoutParam) {
  feature_list_.InitAndEnableFeatureWithParameters(
      omnibox::kOmniboxWebUIPopupShareAcrossWindows,
      {{omnibox::kOmniboxWebUIPopupShareDropIdleOnMemoryPressure.name,
        "false"}});
  OmniboxPopupWebUIPool pool;
  EXPECT_EQ(memory_consumer_registry_.size(), 0u);
}

// Memory pressure that drops the idle popups records how many it dropped.
TEST_F(OmniboxPopupWebUIPoolTest, RecordsIdlePopupsDroppedOnMemoryPressure) {
  feature_list_.InitAndEnableFeatureWithParameters(
      omnibox::kOmniboxWebUIPopupShareAcrossWindows,
      {{omnibox::kOmniboxWebUIPopupShareDropIdleOnMemoryPressure.name,
        "true"}});
  constexpr char kHistogram[] =
      "Omnibox.Popup.Shared.IdlePopupsDroppedOnMemoryPressure";
  base::HistogramTester histograms;
  OmniboxPopupWebUIPool pool;

  memory_consumer_registry_.NotifyUpdateMemoryLimitAndRelease(
      base::MemoryLimit::ModeratePressureThreshold());

  histograms.ExpectTotalCount(kHistogram, 0);

  memory_consumer_registry_.NotifyUpdateMemoryLimitAndRelease(
      base::MemoryLimit::CriticalPressureThreshold());

  histograms.ExpectUniqueSample(kHistogram, 0, 1);
}

// By default only critical memory pressure drops the idle popups.
TEST_F(OmniboxPopupWebUIPoolTest, DropsIdlePopupsUnderCriticalPressure) {
  EXPECT_FALSE(OmniboxPopupWebUIPool::ShouldDropIdleWebUIContents(
      base::MemoryLimit::NoPressureThreshold()));
  EXPECT_FALSE(OmniboxPopupWebUIPool::ShouldDropIdleWebUIContents(
      base::MemoryLimit::ModeratePressureThreshold()));
  EXPECT_TRUE(OmniboxPopupWebUIPool::ShouldDropIdleWebUIContents(
      base::MemoryLimit::CriticalPressureThreshold()));
}

TEST_F(OmniboxPopupWebUIPoolTest,
       DropsIdlePopupsUnderModeratePressureWithParam) {
  feature_list_.InitAndEnableFeatureWithParameters(
      omnibox::kOmniboxWebUIPopupShareAcrossWindows,
      {{omnibox::kOmniboxWebUIPopupShareDropIdleOnModeratePressure.name,
        "true"}});
  EXPECT_FALSE(OmniboxPopupWebUIPool::ShouldDropIdleWebUIContents(
      base::MemoryLimit::NoPressureThreshold()));
  EXPECT_TRUE(OmniboxPopupWebUIPool::ShouldDropIdleWebUIContents(
      base::MemoryLimit::ModeratePressureThreshold()));
}

// Park-on-close defaults to off on ChromeOS and on elsewhere.
TEST_F(OmniboxPopupWebUIPoolTest, ParkOnClosePlatformDefault) {
  EXPECT_EQ(omnibox::kOmniboxWebUIPopupShareParkOnClose.Get(),
            !BUILDFLAG(IS_CHROMEOS));
}

// `Shutdown()` unregisters the pool from memory pressure notifications.
TEST_F(OmniboxPopupWebUIPoolTest, ShutdownUnregistersMemoryConsumer) {
  feature_list_.InitAndEnableFeatureWithParameters(
      omnibox::kOmniboxWebUIPopupShareAcrossWindows,
      {{omnibox::kOmniboxWebUIPopupShareDropIdleOnMemoryPressure.name,
        "true"}});
  OmniboxPopupWebUIPool pool;
  ASSERT_EQ(memory_consumer_registry_.size(), 1u);

  pool.Shutdown();
  EXPECT_EQ(memory_consumer_registry_.size(), 0u);
}

// Removing a host without content does not mark the holder as closed.
TEST_F(OmniboxPopupWebUIPoolTest, RemoveEmptyHostDoesNotMarkHolderClosed) {
  OmniboxPopupWebUIPool pool;
  EmptyFakePoolHost host(OmniboxPopupState::kClassic);
  pool.AddHost(&host);
  pool.RemoveHost(&host, OmniboxPopupState::kClassic);
  EXPECT_FALSE(pool.ConsumeHolderClosed(OmniboxPopupState::kClassic));
}

// `Shutdown()` clears registered hosts and clients so clients destroyed after
// `Shutdown()` (during two-phase `KeyedService` teardown) do not leave
// dangling pointers in the pool.
TEST_F(OmniboxPopupWebUIPoolTest,
       ShutdownClearsHostsAndClientsBeforeClientDestroyed) {
  OmniboxPopupWebUIPool pool;
  auto host = std::make_unique<EmptyFakePoolHost>(OmniboxPopupState::kClassic);
  auto client = std::make_unique<OmniboxPopupWebUIPoolClient>(*host, pool);
  ASSERT_EQ(pool.HostCountForTesting(), 1u);
  ASSERT_EQ(pool.ClientCountForTesting(), 1u);

  pool.Shutdown();
  EXPECT_EQ(pool.HostCountForTesting(), 0u);
  EXPECT_EQ(pool.ClientCountForTesting(), 0u);
  client.reset();
  host.reset();
}
