// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_icon.h"

#include <memory>

#include "build/branding_buildflags.h"
#include "chrome/browser/search_engines/template_url_service_factory_test_util.h"
#include "chrome/test/base/testing_profile.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_id.h"
#include "ui/color/color_variant.h"
#include "ui/gfx/geometry/size.h"

namespace omnibox_everywhere {
namespace {

class OmniboxEverywhereIconTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
};

TEST_F(OmniboxEverywhereIconTest,
       GetOmniboxEverywhereImageModelNullServiceReturnsSearchIcon) {
  const ui::ImageModel icon =
      GetOmniboxEverywhereImageModel(nullptr, ui::kColorSysOnSurface);
  ASSERT_TRUE(icon.IsVectorIcon());
  EXPECT_EQ(icon.GetVectorIcon().vector_icon(), &vector_icons::kSearchIcon);
  EXPECT_EQ(icon.GetVectorIcon().icon_size(), 16);
}

TEST_F(OmniboxEverywhereIconTest,
       GetOmniboxEverywhereImageModelFollowsDefaultSearchEngine) {
  TemplateURLServiceFactoryTestUtil template_url_service_util(&profile_);
  template_url_service_util.VerifyLoad();
  TemplateURLService* template_url_service = template_url_service_util.model();
  ASSERT_TRUE(template_url_service);

  auto set_default_search_provider = [&](bool is_google) {
    TemplateURLData data;
    data.SetShortName(is_google ? u"Google" : u"Other");
    data.SetKeyword(is_google ? u"google.com" : u"other.com");
    data.SetURL(is_google ? "https://www.google.com/search?q={searchTerms}"
                          : "https://www.other.com/search?q={searchTerms}");
    template_url_service->SetUserSelectedDefaultSearchProvider(
        template_url_service->Add(std::make_unique<TemplateURL>(data)));
  };

  set_default_search_provider(/*is_google=*/true);
  const ui::ImageModel google_icon = GetOmniboxEverywhereImageModel(
      template_url_service, ui::kColorSysOnSurface);
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  ASSERT_TRUE(google_icon.IsImage());
  EXPECT_EQ(google_icon.Size(), gfx::Size(16, 16));
#else
  ASSERT_TRUE(google_icon.IsVectorIcon());
  EXPECT_EQ(google_icon.GetVectorIcon().vector_icon(),
            &vector_icons::kSearchIcon);
  EXPECT_EQ(google_icon.GetVectorIcon().icon_size(), 16);
#endif

  set_default_search_provider(/*is_google=*/false);
  const ui::ImageModel non_google_icon = GetOmniboxEverywhereImageModel(
      template_url_service, ui::kColorSysOnSurface);
  ASSERT_TRUE(non_google_icon.IsVectorIcon());
  EXPECT_EQ(non_google_icon.GetVectorIcon().vector_icon(),
            &vector_icons::kSearchIcon);
  EXPECT_EQ(non_google_icon.GetVectorIcon().icon_size(), 16);
}

}  // namespace
}  // namespace omnibox_everywhere
