// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/web_distiller/content/browser/distiller_javascript_service_impl.h"

#include <memory>
#include <utility>

#include "base/memory/raw_ref.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/web_distiller/content/common/mojom/distiller_javascript_service.mojom.h"
#include "components/web_distiller/core/distilled_page_prefs.h"
#include "components/web_distiller/core/distiller.h"
#include "components/web_distiller/core/distiller_page.h"
#include "components/web_distiller/core/distiller_ui_handle.h"
#include "components/web_distiller/core/mojom/distilled_page_prefs.mojom.h"
#include "components/web_distiller/core/web_distiller_service.h"
#include "content/public/test/test_renderer_host.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace web_distiller {
namespace {

class FakeDistillerUIHandle : public DistillerUIHandle {
 public:
  explicit FakeDistillerUIHandle(int& open_settings_count)
      : open_settings_count_(open_settings_count) {}

  ~FakeDistillerUIHandle() override = default;

  void OpenSettings() override { ++open_settings_count_.get(); }

 private:
  const raw_ref<int> open_settings_count_;
};

class DistillerJavaScriptServiceImplTest
    : public content::RenderViewHostTestHarness {
 public:
  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    DistilledPagePrefs::RegisterProfilePrefs(pref_service_.registry());
    NavigateAndCommit(GURL("https://example.com/"));
  }

 protected:
  void CreateService(std::unique_ptr<DistillerUIHandle> ui_handle) {
    service_ = std::make_unique<WebDistillerService>(
        /*distiller_factory=*/nullptr,
        /*distiller_page_factory=*/nullptr,
        std::make_unique<DistilledPagePrefs>(&pref_service_),
        std::move(ui_handle));
  }

  mojo::Remote<mojom::DistillerJavaScriptService> BindService() {
    mojo::Remote<mojom::DistillerJavaScriptService> remote;
    CreateDistillerJavaScriptService(*main_rfh(), service_->GetWeakPtr(),
                                     remote.BindNewPipeAndPassReceiver());
    return remote;
  }

  sync_preferences::TestingPrefServiceSyncable pref_service_;
  int open_settings_count_ = 0;
  std::unique_ptr<WebDistillerService> service_;
};

TEST_F(DistillerJavaScriptServiceImplTest, OpenSettingsForwardsToUIHandle) {
  CreateService(std::make_unique<FakeDistillerUIHandle>(open_settings_count_));
  mojo::Remote<mojom::DistillerJavaScriptService> remote = BindService();

  remote->HandleDistillerOpenSettingsCall();
  remote.FlushForTesting();

  EXPECT_EQ(1, open_settings_count_);
  EXPECT_TRUE(remote.is_connected());
}

TEST_F(DistillerJavaScriptServiceImplTest, OpenSettingsNoOpWhenUIHandleIsNull) {
  CreateService(/*ui_handle=*/nullptr);
  mojo::Remote<mojom::DistillerJavaScriptService> remote = BindService();

  remote->HandleDistillerOpenSettingsCall();
  remote.FlushForTesting();

  EXPECT_TRUE(remote.is_connected());
}

TEST_F(DistillerJavaScriptServiceImplTest,
       StorePrefsForwardToDistilledPagePrefs) {
  CreateService(/*ui_handle=*/nullptr);
  mojo::Remote<mojom::DistillerJavaScriptService> remote = BindService();

  remote->HandleStoreThemePref(mojom::Theme::kDark);
  remote->HandleStoreFontFamilyPref(mojom::FontFamily::kMonospace);
  remote->HandleStoreFontScalingPref(1.5f);
  remote.FlushForTesting();

  EXPECT_TRUE(remote.is_connected());
  DistilledPagePrefs* prefs = service_->GetDistilledPagePrefs();
  EXPECT_EQ(mojom::Theme::kDark, prefs->GetTheme());
  EXPECT_EQ(mojom::FontFamily::kMonospace, prefs->GetFontFamily());
  EXPECT_FLOAT_EQ(1.5f, prefs->GetFontScaling());
}

TEST_F(DistillerJavaScriptServiceImplTest,
       HandlersAreNoOpWhenServiceDestroyed) {
  CreateService(std::make_unique<FakeDistillerUIHandle>(open_settings_count_));
  mojo::Remote<mojom::DistillerJavaScriptService> remote = BindService();

  service_.reset();

  remote->HandleDistillerOpenSettingsCall();
  remote->HandleStoreThemePref(mojom::Theme::kDark);
  remote->HandleStoreFontFamilyPref(mojom::FontFamily::kMonospace);
  remote->HandleStoreFontScalingPref(1.5f);
  remote.FlushForTesting();

  EXPECT_TRUE(remote.is_connected());
  EXPECT_EQ(0, open_settings_count_);

  DistilledPagePrefs prefs(&pref_service_);
  EXPECT_EQ(mojom::Theme::kLight, prefs.GetTheme());
  EXPECT_EQ(mojom::FontFamily::kSansSerif, prefs.GetFontFamily());
  EXPECT_FLOAT_EQ(1.0f, prefs.GetFontScaling());
}

TEST_F(DistillerJavaScriptServiceImplTest,
       InvalidFontScaleReportsBadMessageWhenServiceDestroyed) {
  CreateService(/*ui_handle=*/nullptr);
  mojo::Remote<mojom::DistillerJavaScriptService> remote = BindService();

  service_.reset();

  mojo::test::BadMessageObserver bad_message_observer;
  remote->HandleStoreFontScalingPref(kMaxFontScale + 1.0f);
  remote.FlushForTesting();

  ASSERT_TRUE(bad_message_observer.got_bad_message());
  EXPECT_EQ("Invalid font scale", bad_message_observer.WaitForBadMessage());
  EXPECT_FALSE(remote.is_connected());
}

}  // namespace
}  // namespace web_distiller
