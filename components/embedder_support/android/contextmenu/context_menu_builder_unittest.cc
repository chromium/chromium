// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/embedder_support/android/contextmenu/context_menu_builder.h"

#include <optional>
#include <string>

#include "base/android/jni_android.h"
#include "base/android/jni_string.h"
#include "base/android/scoped_java_ref.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/test/test_renderer_host.h"
#include "services/network/public/mojom/referrer_policy.mojom-shared.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/embedder_support/android/native_j_unittests_jni/ContextMenuBuilderUnittest_jni.h"

namespace context_menu {
namespace {

class ContextMenuBuilderTest : public content::RenderViewHostTestHarness {
 protected:
  struct ContextMenuReferrerInfo {
    std::optional<std::string> referrer_url = "https://unexpected.example/";
    int referrer_policy = -2;
    std::string page_url;
  };

  void BuildAndExtractInfo(const content::ContextMenuParams& params,
                           ContextMenuReferrerInfo& out) {
    JNIEnv* env = base::android::AttachCurrentThread();
    ASSERT_NE(env, nullptr);
    ASSERT_NE(main_rfh(), nullptr);

    base::android::ScopedJavaGlobalRef<jobject> java_params =
        BuildJavaContextMenuParams(params, /*menu_model=*/nullptr, *main_rfh());
    ASSERT_FALSE(java_params.is_null());

    out.referrer_url =
        Java_ContextMenuBuilderUnittest_getReferrerUrl(env, java_params);
    out.referrer_policy =
        Java_ContextMenuBuilderUnittest_getReferrerPolicy(env, java_params);
    out.page_url =
        Java_ContextMenuBuilderUnittest_getPageUrlSpec(env, java_params);
    Java_ContextMenuBuilderUnittest_destroy(env, java_params);
  }
};

TEST_F(ContextMenuBuilderTest, EmptyFrameUrlSubframeDoesNotFallbackToPageUrl) {
  content::ContextMenuParams params;
  params.page_url = GURL("https://top.example/path?param=value");
  params.frame_url = GURL();
  params.link_url = GURL("https://dest.example/target");
  params.is_subframe = true;
  params.referrer_policy = network::mojom::ReferrerPolicy::kAlways;

  ContextMenuReferrerInfo info;
  ASSERT_NO_FATAL_FAILURE(BuildAndExtractInfo(params, info));
  EXPECT_EQ(info.referrer_url, std::nullopt);
  EXPECT_EQ(info.referrer_policy, -1);
  EXPECT_EQ(info.page_url, params.page_url.spec());
}

TEST_F(ContextMenuBuilderTest, EmptyFrameUrlMainFrameDoesNotFallbackToPageUrl) {
  content::ContextMenuParams params;
  params.page_url = GURL("https://top.example/path?param=value");
  params.frame_url = GURL();
  params.link_url = GURL("https://dest.example/target");
  params.is_subframe = false;
  params.referrer_policy = network::mojom::ReferrerPolicy::kAlways;

  ContextMenuReferrerInfo info;
  ASSERT_NO_FATAL_FAILURE(BuildAndExtractInfo(params, info));
  EXPECT_EQ(info.referrer_url, std::nullopt);
  EXPECT_EQ(info.referrer_policy, -1);
  EXPECT_EQ(info.page_url, params.page_url.spec());
}

TEST_F(ContextMenuBuilderTest,
       CommittedMainFrameUsesSanitizedFrameUrlAsReferrer) {
  content::ContextMenuParams params;
  params.page_url = GURL("https://user:pass@top.example/article?q=1#section");
  params.frame_url = params.page_url;
  params.link_url = GURL("https://dest.example/target");
  params.is_subframe = false;
  params.referrer_policy =
      network::mojom::ReferrerPolicy::kStrictOriginWhenCrossOrigin;

  ContextMenuReferrerInfo info;
  ASSERT_NO_FATAL_FAILURE(BuildAndExtractInfo(params, info));
  EXPECT_EQ(info.referrer_url, "https://top.example/article?q=1");
  EXPECT_EQ(info.referrer_policy,
            static_cast<int>(
                network::mojom::ReferrerPolicy::kStrictOriginWhenCrossOrigin));
}

TEST_F(ContextMenuBuilderTest, CommittedSubframeUsesFrameUrlNotPageUrl) {
  content::ContextMenuParams params;
  params.page_url = GURL("https://top.example/path?param=value");
  params.frame_url = GURL("https://user:pass@sub.example/frame?q=sub#frag");
  params.link_url = GURL("https://dest.example/target");
  params.is_subframe = true;
  params.referrer_policy = network::mojom::ReferrerPolicy::kAlways;

  ContextMenuReferrerInfo info;
  ASSERT_NO_FATAL_FAILURE(BuildAndExtractInfo(params, info));
  EXPECT_EQ(info.referrer_url, "https://sub.example/frame?q=sub");
  EXPECT_EQ(info.referrer_policy,
            static_cast<int>(network::mojom::ReferrerPolicy::kAlways));
}

TEST_F(ContextMenuBuilderTest, NonReferrerSchemeFrameUrlProducesNullReferrer) {
  content::ContextMenuParams params;
  params.page_url = GURL("https://top.example/page");
  params.frame_url = GURL("about:blank");
  params.link_url = GURL("https://dest.example/target");
  params.is_subframe = true;
  params.referrer_policy = network::mojom::ReferrerPolicy::kAlways;

  ContextMenuReferrerInfo info;
  ASSERT_NO_FATAL_FAILURE(BuildAndExtractInfo(params, info));
  EXPECT_EQ(info.referrer_url, std::nullopt);
  EXPECT_EQ(info.referrer_policy, -1);
}

}  // namespace
}  // namespace context_menu

DEFINE_JNI(ContextMenuBuilderUnittest)
