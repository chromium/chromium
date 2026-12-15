// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/webui/color_change_listener/color_change_handler.h"

#include <string>

#include "base/strings/string_number_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_provider_key.h"
#include "ui/color/color_provider_source.h"
#include "ui/color/color_provider_utils.h"
#include "ui/webui/resources/cr_components/color_change_listener/color_change_listener.mojom.h"

namespace ui {
namespace {

class MockPage : public color_change_listener::mojom::Page {
 public:
  MockPage() = default;
  ~MockPage() override = default;

  MOCK_METHOD(void,
              OnColorProviderChanged,
              (const std::string& version),
              (override));

  mojo::PendingRemote<color_change_listener::mojom::Page> BindAndGetRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

 private:
  mojo::Receiver<color_change_listener::mojom::Page> receiver_{this};
};

class TestColorProviderSource : public ColorProviderSource {
 public:
  TestColorProviderSource() = default;
  ~TestColorProviderSource() override = default;

  const ColorProvider* GetColorProvider() const override {
    return &color_provider_;
  }

  RendererColorMap GetRendererColorMap(
      ColorProviderKey::ColorMode color_mode,
      ColorProviderKey::ForcedColors forced_colors) const override {
    return {};
  }

 protected:
  ColorProviderKey GetColorProviderKey() const override { return {}; }

 private:
  ColorProvider color_provider_;
};

class ColorChangeHandlerTest : public content::RenderViewHostTestHarness {
 public:
  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    // Detach from `DefaultColorProviderSource` so ambient OS theme
    // notifications (e.g. `NativeThemeMac` when pumping the run loop) cannot
    // replace the `ColorProvider` or fire extra notifications mid-test.
    web_contents()->SetColorProviderSource(&color_provider_source_);
  }

  void TearDown() override {
    web_contents()->SetColorProviderSource(nullptr);
    content::RenderViewHostTestHarness::TearDown();
  }

 private:
  content::ContentBrowserClient test_browser_client_;
  content::ScopedContentBrowserClientSetting browser_client_setting_{
      &test_browser_client_};
  TestColorProviderSource color_provider_source_;
};

TEST_F(ColorChangeHandlerTest, SendsEmptyVersionWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kWebUIVersionedColorsCss);

  auto* handler = ColorChangeHandler::GetOrCreateForCurrentDocument(main_rfh());
  testing::StrictMock<MockPage> page;
  EXPECT_CALL(page, OnColorProviderChanged("")).Times(2);

  handler->SetPage(page.BindAndGetRemote());
  handler->OnColorProviderChanged();
  page.FlushForTesting();
}

TEST_F(ColorChangeHandlerTest, SendsColorProviderUniqueIdWhenFeatureEnabled) {
  base::test::ScopedFeatureList feature_list(
      features::kWebUIVersionedColorsCss);

  const std::string expected_version =
      base::NumberToString(web_contents()->GetColorProvider().unique_id());

  auto* handler = ColorChangeHandler::GetOrCreateForCurrentDocument(main_rfh());
  testing::StrictMock<MockPage> page;
  EXPECT_CALL(page, OnColorProviderChanged(expected_version)).Times(2);

  handler->SetPage(page.BindAndGetRemote());
  handler->OnColorProviderChanged();
  page.FlushForTesting();
}

}  // namespace
}  // namespace ui
