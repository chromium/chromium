// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/webui/personalization_app/mojom/personalization_app_mojom_traits.h"

#include <initializer_list>
#include <string_view>
#include <vector>

#include "ash/webui/personalization_app/mojom/personalization_app.mojom.h"
#include "ash/webui/personalization_app/proto/backdrop_wallpaper.pb.h"
#include "mojo/public/cpp/bindings/struct_traits.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace ash::personalization_app {

namespace {

using WallpaperCollectionTraits =
    mojo::StructTraits<mojom::WallpaperCollectionDataView,
                       backdrop::Collection>;
using WallpaperImageTraits =
    mojo::StructTraits<mojom::WallpaperImageDataView, backdrop::Image>;

backdrop::Image MakeImage(std::string_view image_url) {
  backdrop::Image image;
  image.set_asset_id(1u);
  image.set_unit_id(1u);
  image.set_image_url(image_url);
  return image;
}

backdrop::Collection MakeCollection(
    std::initializer_list<std::string_view> preview_urls) {
  backdrop::Collection collection;
  collection.set_collection_id("test_collection_id");
  collection.set_collection_name("Test Collection");
  for (std::string_view preview_url : preview_urls) {
    collection.add_preview()->set_image_url(preview_url);
  }
  return collection;
}

TEST(PersonalizationAppMojomTraitsTest, WallpaperImageRequiresHttpOrHttpsUrl) {
  EXPECT_FALSE(
      WallpaperImageTraits::IsNull(MakeImage("https://example.com/image.png")));
  EXPECT_FALSE(
      WallpaperImageTraits::IsNull(MakeImage("http://example.com/image.png")));

  EXPECT_TRUE(WallpaperImageTraits::IsNull(
      MakeImage("data:image/png;base64,iVBORw0KGgo=")));
  EXPECT_TRUE(WallpaperImageTraits::IsNull(
      MakeImage("chrome://resources/images/error.svg")));
  EXPECT_TRUE(WallpaperImageTraits::IsNull(
      MakeImage("chrome-untrusted://sample/image.png")));
  EXPECT_TRUE(WallpaperImageTraits::IsNull(MakeImage("file:///image.png")));
  EXPECT_TRUE(WallpaperImageTraits::IsNull(MakeImage("about:blank")));
  EXPECT_TRUE(WallpaperImageTraits::IsNull(MakeImage("not a valid url")));
  EXPECT_TRUE(WallpaperImageTraits::IsNull(MakeImage("")));
}

TEST(PersonalizationAppMojomTraitsTest,
     WallpaperImageRequiresImageUrlAndAssetId) {
  backdrop::Image image;
  EXPECT_TRUE(WallpaperImageTraits::IsNull(image));

  image.set_image_url("https://example.com/image.png");
  EXPECT_TRUE(WallpaperImageTraits::IsNull(image));

  image.set_asset_id(1u);
  EXPECT_FALSE(WallpaperImageTraits::IsNull(image));
}

TEST(PersonalizationAppMojomTraitsTest,
     WallpaperCollectionPreviewsRequireHttpOrHttpsUrls) {
  const backdrop::Collection collection = MakeCollection({
      "https://example.com/a.png",
      "data:image/png;base64,iVBORw0KGgo=",
      "chrome://resources/images/error.svg",
      "not a valid url",
      "http://example.com/b.png",
  });

  EXPECT_EQ(std::vector<GURL>({GURL("https://example.com/a.png"),
                               GURL("http://example.com/b.png")}),
            WallpaperCollectionTraits::previews(collection));
}

TEST(PersonalizationAppMojomTraitsTest, WallpaperCollectionRequiresIdAndName) {
  backdrop::Collection collection;
  collection.add_preview()->set_image_url("https://example.com/a.png");
  EXPECT_TRUE(WallpaperCollectionTraits::IsNull(collection));

  collection.set_collection_id("test_collection_id");
  EXPECT_TRUE(WallpaperCollectionTraits::IsNull(collection));

  collection.set_collection_name("Test Collection");
  EXPECT_FALSE(WallpaperCollectionTraits::IsNull(collection));
}

TEST(PersonalizationAppMojomTraitsTest,
     WallpaperCollectionRequiresHttpOrHttpsPreview) {
  EXPECT_TRUE(WallpaperCollectionTraits::IsNull(MakeCollection({})));

  EXPECT_TRUE(WallpaperCollectionTraits::IsNull(
      MakeCollection({"data:image/png;base64,iVBORw0KGgo=",
                      "chrome://resources/images/error.svg"})));

  EXPECT_FALSE(WallpaperCollectionTraits::IsNull(MakeCollection(
      {"data:image/png;base64,iVBORw0KGgo=", "https://example.com/a.png"})));
}

}  // namespace

}  // namespace ash::personalization_app
