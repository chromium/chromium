// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/css/style_image_cache.h"

#include "base/functional/callback.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/bind.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/core/loader/resource/image_resource_content.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/style/style_fetched_image.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/bindings/dom_wrapper_world.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_parameters.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_fetcher.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/url_test_helpers.h"

namespace blink {

namespace {
constexpr char kTestResourceFilename[] = "background_image.png";
constexpr char kTestResourceMimeType[] = "image/png";
}  // namespace

class StyleImageCacheTest : public PageTestBase {
 protected:
  void SetUp() override {
    PageTestBase::SetUp();
    GetDocument().SetBaseURLOverride(KURL("http://test.com"));
  }
  const HeapHashMap<String, WeakMember<ImageResourceContent>>&
  FetchedImageMap() {
    return GetDocument().GetStyleEngine().style_image_cache_.fetched_image_map_;
  }
  ImageResourceContent* CacheImageContent(FetchParameters& params) {
    return GetDocument().GetStyleEngine().style_image_cache_.CacheImageContent(
        GetDocument().Fetcher(), params);
  }
};

TEST_F(StyleImageCacheTest, DuplicateBackgroundImageURLs) {
  SetBodyInnerHTML(R"HTML(
    <style>
      .rule1 { background-image: url(url.png) }
      .rule2 { background-image: url(url.png) }
    </style>
    <div id="target"></div>
  )HTML");

  Element* target = GetDocument().getElementById(AtomicString("target"));
  ASSERT_TRUE(target);
  ASSERT_FALSE(target->ComputedStyleRef().BackgroundLayers().GetImage());

  target->setAttribute(html_names::kClassAttr, AtomicString("rule1"));
  UpdateAllLifecyclePhasesForTest();

  StyleImage* rule1_image =
      target->ComputedStyleRef().BackgroundLayers().GetImage();
  EXPECT_TRUE(rule1_image);

  target->setAttribute(html_names::kClassAttr, AtomicString("rule2"));
  UpdateAllLifecyclePhasesForTest();

  StyleImage* rule2_image =
      target->ComputedStyleRef().BackgroundLayers().GetImage();
  EXPECT_EQ(*rule1_image, *rule2_image);
}

TEST_F(StyleImageCacheTest, DifferingFragmentsBackgroundImageURLs) {
  SetBodyInnerHTML(R"HTML(
    <style>
      .rule1 { background-image: url(url.svg#a) }
      .rule2 { background-image: url(url.svg#b) }
    </style>
    <div id="target"></div>
  )HTML");

  Element* target = GetDocument().getElementById(AtomicString("target"));
  ASSERT_TRUE(target);
  ASSERT_FALSE(target->ComputedStyleRef().BackgroundLayers().GetImage());

  target->setAttribute(html_names::kClassAttr, AtomicString("rule1"));
  UpdateAllLifecyclePhasesForTest();

  StyleImage* rule1_image =
      target->ComputedStyleRef().BackgroundLayers().GetImage();
  EXPECT_TRUE(rule1_image);

  target->setAttribute(html_names::kClassAttr, AtomicString("rule2"));
  UpdateAllLifecyclePhasesForTest();

  StyleImage* rule2_image =
      target->ComputedStyleRef().BackgroundLayers().GetImage();
  EXPECT_NE(*rule1_image, *rule2_image);
  EXPECT_EQ(rule1_image->CachedImage(), rule2_image->CachedImage());
}

TEST_F(StyleImageCacheTest, CustomPropertyURL) {
  SetBodyInnerHTML(R"HTML(
    <style>
      :root { --bg: url(url.png) }
      #target { background-image: var(--bg) }
      .green { background-color: green }
    </style>
    <div id="target"></div>
  )HTML");

  Element* target = GetDocument().getElementById(AtomicString("target"));

  StyleImage* initial_image =
      target->ComputedStyleRef().BackgroundLayers().GetImage();
  EXPECT_TRUE(initial_image);

  target->setAttribute(html_names::kClassAttr, AtomicString("green"));
  UpdateAllLifecyclePhasesForTest();

  StyleImage* image_after_recalc =
      target->ComputedStyleRef().BackgroundLayers().GetImage();
  EXPECT_EQ(*initial_image, *image_after_recalc);
}

TEST_F(StyleImageCacheTest, ComputedValueRelativePath) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #target1 { background-image: url(http://test.com/url.png) }
      #target2 { background-image: url(url.png) }
    </style>
    <div id="target1"></div>
    <div id="target2"></div>
  )HTML");

  Element* target1 = GetDocument().getElementById(AtomicString("target1"));
  Element* target2 = GetDocument().getElementById(AtomicString("target2"));

  // Resolves to the same absolute url. Can share the underlying
  // ImageResourceContent since the computed value is the absolute url.
  EXPECT_EQ(*target1->ComputedStyleRef().BackgroundLayers().GetImage(),
            *target2->ComputedStyleRef().BackgroundLayers().GetImage());

  const CSSProperty& property =
      CSSProperty::Get(CSSPropertyID::kBackgroundImage);
  EXPECT_EQ(property
                .CSSValueFromComputedStyle(target1->ComputedStyleRef(), nullptr,
                                           false, CSSValuePhase::kComputedValue)
                ->CssText(),
            "url(\"http://test.com/url.png\")");
  EXPECT_EQ(property
                .CSSValueFromComputedStyle(target2->ComputedStyleRef(), nullptr,
                                           false, CSSValuePhase::kComputedValue)
                ->CssText(),
            "url(\"http://test.com/url.png\")");
}

TEST_F(StyleImageCacheTest, WeakReferenceGC) {
  SetBodyInnerHTML(R"HTML(
    <style id="sheet">
      #target1 { background-image: url(url.png) }
      #target2 { background-image: url(url2.png) }
    </style>
    <div id="target1"></div>
    <div id="target2"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(FetchedImageMap().Contains("http://test.com/url.png"));
  EXPECT_TRUE(FetchedImageMap().Contains("http://test.com/url2.png"));
  EXPECT_EQ(FetchedImageMap().size(), 2u);

  Element* sheet = GetDocument().getElementById(AtomicString("sheet"));
  ASSERT_TRUE(sheet);
  sheet->remove();
  UpdateAllLifecyclePhasesForTest();
  ThreadState::Current()->CollectAllGarbageForTesting();

  // After the sheet has been removed, the lifecycle update and garbage
  // collection have been run, the weak references in the cache should have been
  // collected.
  EXPECT_FALSE(FetchedImageMap().Contains("http://test.com/url.png"));
  EXPECT_FALSE(FetchedImageMap().Contains("http://test.com/url2.png"));
  EXPECT_EQ(FetchedImageMap().size(), 0u);
}

class StyleImageCacheFrameClientTest : public EmptyLocalFrameClient {
 public:
  // Runs `callback` the next time a URL loader is created, i.e. synchronously
  // inside ImageResourceContent::Fetch().
  void SetOnCreateURLLoader(base::OnceClosure callback) {
    on_create_url_loader_ = std::move(callback);
  }

  std::unique_ptr<URLLoader> CreateURLLoaderForTesting() override {
    if (on_create_url_loader_) {
      std::move(on_create_url_loader_).Run();
    }
    return URLLoaderMockFactory::GetSingletonInstance()->CreateURLLoader();
  }

 private:
  base::OnceClosure on_create_url_loader_;
};

class StyleImageCacheWithLoadingTest : public StyleImageCacheTest {
 public:
  StyleImageCacheWithLoadingTest() = default;
  ~StyleImageCacheWithLoadingTest() override {
    url_test_helpers::UnregisterAllURLsAndClearMemoryCache();
  }

 protected:
  void SetUp() override {
    auto setting_overrider = [](Settings& settings) {
      settings.SetLoadsImagesAutomatically(true);
    };
    frame_client_ = MakeGarbageCollected<StyleImageCacheFrameClientTest>();
    PageTestBase::SetupPageWithClients(nullptr, frame_client_,
                                       setting_overrider);
  }

  Persistent<StyleImageCacheFrameClientTest> frame_client_;
};

TEST_F(StyleImageCacheWithLoadingTest, DuplicateBackgroundImageURLs) {
  SetBodyInnerHTML(R"HTML(
    <style>
      .rule1 { background-image: url(http://test.com/background_image.png) }
      .rule2 { background-image: url(http://test.com/background_image.png) }
    </style>
    <div id="target"></div>
  )HTML");
  url_test_helpers::RegisterMockedURLLoad(
      url_test_helpers::ToKURL("http://test.com/background_image.png"),
      test::CoreTestDataPath(kTestResourceFilename), kTestResourceMimeType);
  Element* target = GetDocument().getElementById(AtomicString("target"));
  ASSERT_TRUE(target);
  ASSERT_FALSE(target->ComputedStyleRef().BackgroundLayers().GetImage());

  target->setAttribute(html_names::kClassAttr, AtomicString("rule1"));
  UpdateAllLifecyclePhasesForTest();
  url_test_helpers::ServeAsynchronousRequests();
  StyleImage* rule1_image =
      target->ComputedStyleRef().BackgroundLayers().GetImage();
  EXPECT_TRUE(rule1_image);
  EXPECT_FALSE(rule1_image->ErrorOccurred());

  target->setAttribute(html_names::kClassAttr, AtomicString("rule2"));
  UpdateAllLifecyclePhasesForTest();
  url_test_helpers::ServeAsynchronousRequests();
  StyleImage* rule2_image =
      target->ComputedStyleRef().BackgroundLayers().GetImage();
  EXPECT_EQ(*rule1_image, *rule2_image);
  EXPECT_FALSE(rule2_image->ErrorOccurred());
}

TEST_F(StyleImageCacheWithLoadingTest, LoadFailedBackgroundImageURL) {
  SetBodyInnerHTML(R"HTML(
    <style>
      .rule1 { background-image: url(http://test.com/background_image.png) }
      .rule2 { background-image: url(http://test.com/background_image.png) }
    </style>
    <div id="target"></div>
  )HTML");
  const auto image_url =
      url_test_helpers::ToKURL("http://test.com/background_image.png");
  url_test_helpers::RegisterMockedErrorURLLoad(image_url);
  Element* target = GetDocument().getElementById(AtomicString("target"));
  ASSERT_TRUE(target);
  ASSERT_FALSE(target->ComputedStyleRef().BackgroundLayers().GetImage());
  target->setAttribute(html_names::kClassAttr, AtomicString("rule1"));
  UpdateAllLifecyclePhasesForTest();
  url_test_helpers::ServeAsynchronousRequests();
  StyleImage* rule1_image1 =
      target->ComputedStyleRef().BackgroundLayers().GetImage();
  EXPECT_TRUE(rule1_image1->ErrorOccurred());
  url_test_helpers::RegisterMockedURLUnregister(image_url);
  url_test_helpers::RegisterMockedURLLoad(
      image_url, test::CoreTestDataPath(kTestResourceFilename),
      kTestResourceMimeType);
  target->setAttribute(html_names::kClassAttr, AtomicString("rule2"));
  UpdateAllLifecyclePhasesForTest();
  url_test_helpers::ServeAsynchronousRequests();
  StyleImage* rule1_image2 =
      target->ComputedStyleRef().BackgroundLayers().GetImage();
  EXPECT_NE(*rule1_image1, *rule1_image2);
  EXPECT_FALSE(rule1_image2->ErrorOccurred());
  EXPECT_TRUE(FetchedImageMap().Contains(image_url.GetString()));
  EXPECT_EQ(FetchedImageMap().size(), 1u);
}

TEST_F(StyleImageCacheWithLoadingTest, DifferingCORSModesImageURLs) {
  SetBodyInnerHTML(R"HTML(
    <style>
      .rule1 { background-image: url(http://test.com/background_image.png) }
      .rule2 { mask-image: url(http://test.com/background_image.png) }
    </style>
    <div id="target"></div>
  )HTML");

  const auto image_url =
      url_test_helpers::ToKURL("http://test.com/background_image.png");
  WebURLResponse response(image_url);
  response.SetMimeType("image/png");
  response.SetHttpHeaderField(http_names::kContentType, kTestResourceMimeType);
  response.SetHttpStatusCode(200);
  // Mark the response as opaque (cross-origin no-cors) so IsCorsSameOrigin()
  // is false:
  response.SetType(network::mojom::FetchResponseType::kOpaque);
  url_test_helpers::RegisterMockedURLLoadWithCustomResponse(
      image_url, test::CoreTestDataPath(kTestResourceFilename), response);

  Element* target = GetDocument().getElementById(AtomicString("target"));
  ASSERT_TRUE(target);
  ASSERT_FALSE(target->ComputedStyleRef().BackgroundLayers().GetImage());

  target->setAttribute(html_names::kClassAttr, AtomicString("rule1"));
  UpdateAllLifecyclePhasesForTest();
  url_test_helpers::ServeAsynchronousRequests();

  ImageResourceContent* rule1_image =
      target->ComputedStyleRef().BackgroundLayers().GetImage()->CachedImage();
  EXPECT_TRUE(rule1_image);

  target->setAttribute(html_names::kClassAttr, AtomicString("rule2"));
  UpdateAllLifecyclePhasesForTest();
  url_test_helpers::ServeAsynchronousRequests();

  ImageResourceContent* rule2_image =
      target->ComputedStyleRef().MaskLayers().GetImage()->CachedImage();
  EXPECT_NE(rule1_image, rule2_image);
}

// ImageResourceContent::Fetch() can synchronously run code that caches more
// images for the same document, e.g. when it lays out an SVG image. Those
// inserts can rehash fetched_image_map_, so CacheImageContent() must not hold
// a reference into the map across Fetch(). crbug.com/589094220
TEST_F(StyleImageCacheWithLoadingTest, CacheImageContentReenteredDuringFetch) {
  constexpr int kInnerCount = 24;
  const KURL outer_url = url_test_helpers::ToKURL("http://test.com/outer.png");
  url_test_helpers::RegisterMockedURLLoad(
      outer_url, test::CoreTestDataPath(kTestResourceFilename),
      kTestResourceMimeType);
  Vector<KURL> inner_urls;
  for (int i = 0; i < kInnerCount; ++i) {
    inner_urls.push_back(url_test_helpers::ToKURL(
        "http://test.com/inner" + base::NumberToString(i) + ".png"));
    url_test_helpers::RegisterMockedURLLoad(
        inner_urls.back(), test::CoreTestDataPath(kTestResourceFilename),
        kTestResourceMimeType);
  }

  Persistent<GCedHeapVector<Member<ImageResourceContent>>> inner_images =
      MakeGarbageCollected<GCedHeapVector<Member<ImageResourceContent>>>();
  frame_client_->SetOnCreateURLLoader(base::BindLambdaForTesting([&]() {
    for (const KURL& url : inner_urls) {
      FetchParameters params(ResourceRequest(url),
                             ResourceLoaderOptions(nullptr));
      inner_images->push_back(CacheImageContent(params));
    }
  }));

  FetchParameters outer_params(ResourceRequest(outer_url),
                               ResourceLoaderOptions(nullptr));
  ImageResourceContent* outer_image = CacheImageContent(outer_params);
  url_test_helpers::ServeAsynchronousRequests();

  ASSERT_TRUE(outer_image);
  ASSERT_EQ(inner_images->size(), static_cast<wtf_size_t>(kInnerCount));
  EXPECT_EQ(outer_image, FetchedImageMap().at(outer_url.GetString()));
  for (int i = 0; i < kInnerCount; ++i) {
    EXPECT_EQ(inner_images->at(i),
              FetchedImageMap().at(inner_urls[i].GetString()));
  }
}

}  // namespace blink
