// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/cr_components/searchbox/cached_screen_session_store.h"

#include <stdint.h>

#include <memory>
#include <utility>

#include "base/functional/callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/contextual_search/pref_names.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/desktop_capture.h"
#include "content/public/browser/desktop_media_id.h"
#include "content/public/test/desktop_capture_test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

class SkBitmap;

namespace {

using content::desktop_capture::RetainedNativeScreenCaptureSession;
using testing::ElementsAre;
using testing::IsEmpty;
using testing::UnorderedElementsAre;

constexpr int64_t kDisplayId = 42;
constexpr int64_t kOtherDisplayId = 43;
constexpr content::DesktopMediaID::Id kSessionId = 1;
constexpr content::DesktopMediaID::Id kOtherSessionId = 2;

// Returns the id of a screen that was picked through the native picker.
content::DesktopMediaID NativePickerScreen(
    content::DesktopMediaID::Id session_id) {
  content::DesktopMediaID media_id(content::DesktopMediaID::TYPE_SCREEN,
                                   session_id);
  media_id.id_type = content::DesktopMediaID::IdType::kNativePickerSession;
  return media_id;
}

class CachedScreenSessionStoreTest : public ChromeRenderViewHostTestHarness {
 protected:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    CachedScreenSessionStore::CreateForWebContents(web_contents());
  }

  CachedScreenSessionStore& store() {
    return *CachedScreenSessionStore::FromWebContents(web_contents());
  }

  void SetContentSharingEnabled(bool enabled) {
    profile()->GetPrefs()->SetInteger(
        contextual_search::kSearchContentSharingSettings,
        static_cast<int>(
            enabled
                ? contextual_search::SearchContentSharingSettingsValue::kEnabled
                : contextual_search::SearchContentSharingSettingsValue::
                      kDisabled));
  }

  // Makes `RetainNativeScreenCaptureSession()` hand out fake sessions, and
  // records which sessions were retained and released.
  content::desktop_capture::
      ScopedRetainedNativeScreenCaptureSessionFactoryForTesting
          session_factory_;
};

TEST_F(CachedScreenSessionStoreTest, RetainCachesSessionForDisplay) {
  const content::DesktopMediaID media_id = NativePickerScreen(kSessionId);
  RetainedNativeScreenCaptureSession* session =
      store().Retain(kDisplayId, media_id);

  ASSERT_TRUE(session);
  EXPECT_EQ(store().Get(kDisplayId), session);
  EXPECT_THAT(store().GetCachedDisplayIds(), ElementsAre(kDisplayId));
  ASSERT_EQ(session_factory_.retain_calls().size(), 1u);
  EXPECT_EQ(session_factory_.retain_calls()[0].source, media_id);
  EXPECT_EQ(session_factory_.retain_calls()[0].idle_timeout, base::Hours(8));
}

TEST_F(CachedScreenSessionStoreTest, RetainUsesIdleTimeoutParam) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kOmniboxEverywhere,
      {{omnibox::kOmniboxEverywhereCachedScreenSessionIdleTimeoutParam.name,
        "5m"}});

  ASSERT_TRUE(store().Retain(kDisplayId, NativePickerScreen(kSessionId)));

  ASSERT_EQ(session_factory_.retain_calls().size(), 1u);
  EXPECT_EQ(session_factory_.retain_calls()[0].idle_timeout, base::Minutes(5));
}

TEST_F(CachedScreenSessionStoreTest, RetainReturnsNullIfRetentionFails) {
  session_factory_.set_retention_available(false);

  EXPECT_FALSE(store().Retain(kDisplayId, NativePickerScreen(kSessionId)));

  EXPECT_FALSE(store().Get(kDisplayId));
  EXPECT_THAT(store().GetCachedDisplayIds(), IsEmpty());
}

TEST_F(CachedScreenSessionStoreTest, RetainReplacesSessionCachedForDisplay) {
  ASSERT_TRUE(store().Retain(kDisplayId, NativePickerScreen(kSessionId)));
  RetainedNativeScreenCaptureSession* new_session =
      store().Retain(kDisplayId, NativePickerScreen(kOtherSessionId));

  ASSERT_TRUE(new_session);
  // Replacing the first session released it.
  EXPECT_THAT(session_factory_.released_session_ids(), ElementsAre(kSessionId));
  EXPECT_EQ(store().Get(kDisplayId), new_session);
  EXPECT_THAT(store().GetCachedDisplayIds(), ElementsAre(kDisplayId));
}

TEST_F(CachedScreenSessionStoreTest, FailedRetainKeepsSessionCachedForDisplay) {
  RetainedNativeScreenCaptureSession* session =
      store().Retain(kDisplayId, NativePickerScreen(kSessionId));
  ASSERT_TRUE(session);

  session_factory_.set_retention_available(false);
  EXPECT_FALSE(store().Retain(kDisplayId, NativePickerScreen(kOtherSessionId)));

  EXPECT_THAT(session_factory_.released_session_ids(), IsEmpty());
  EXPECT_EQ(store().Get(kDisplayId), session);
}

TEST_F(CachedScreenSessionStoreTest, EvictReleasesSessionOfDisplay) {
  ASSERT_TRUE(store().Retain(kDisplayId, NativePickerScreen(kSessionId)));
  RetainedNativeScreenCaptureSession* other_session =
      store().Retain(kOtherDisplayId, NativePickerScreen(kOtherSessionId));
  ASSERT_TRUE(other_session);

  store().Evict(kDisplayId);

  EXPECT_THAT(session_factory_.released_session_ids(), ElementsAre(kSessionId));
  EXPECT_FALSE(store().Get(kDisplayId));
  EXPECT_EQ(store().Get(kOtherDisplayId), other_session);
  EXPECT_THAT(store().GetCachedDisplayIds(), ElementsAre(kOtherDisplayId));
}

TEST_F(CachedScreenSessionStoreTest, EvictWithoutSessionDoesNothing) {
  ASSERT_TRUE(store().Retain(kDisplayId, NativePickerScreen(kSessionId)));

  store().Evict(kOtherDisplayId);

  EXPECT_THAT(session_factory_.released_session_ids(), IsEmpty());
  EXPECT_THAT(store().GetCachedDisplayIds(), ElementsAre(kDisplayId));
}

TEST_F(CachedScreenSessionStoreTest, ClearReleasesAllSessions) {
  ASSERT_TRUE(store().Retain(kDisplayId, NativePickerScreen(kSessionId)));
  ASSERT_TRUE(
      store().Retain(kOtherDisplayId, NativePickerScreen(kOtherSessionId)));

  store().Clear();

  EXPECT_THAT(session_factory_.released_session_ids(),
              UnorderedElementsAre(kSessionId, kOtherSessionId));
  EXPECT_THAT(store().GetCachedDisplayIds(), IsEmpty());
}

TEST_F(CachedScreenSessionStoreTest, DestroyingWebContentsReleasesAllSessions) {
  ASSERT_TRUE(store().Retain(kDisplayId, NativePickerScreen(kSessionId)));
  ASSERT_TRUE(
      store().Retain(kOtherDisplayId, NativePickerScreen(kOtherSessionId)));

  DeleteContents();

  EXPECT_THAT(session_factory_.released_session_ids(),
              UnorderedElementsAre(kSessionId, kOtherSessionId));
}

TEST_F(CachedScreenSessionStoreTest,
       SetSessionForTestingReplacesExistingSession) {
  ASSERT_TRUE(store().Retain(kDisplayId, NativePickerScreen(kSessionId)));

  class DummySession : public RetainedNativeScreenCaptureSession {
   public:
    std::unique_ptr<content::desktop_capture::ScreenshotCaptureRequest>
    CaptureScreenshot(
        base::OnceCallback<void(const SkBitmap&)> callback) override {
      return nullptr;
    }
  };
  auto dummy = std::make_unique<DummySession>();
  RetainedNativeScreenCaptureSession* dummy_ptr = dummy.get();

  store().SetSessionForTesting(kDisplayId, std::move(dummy));

  EXPECT_THAT(session_factory_.released_session_ids(), ElementsAre(kSessionId));
  EXPECT_EQ(store().Get(kDisplayId), dummy_ptr);
}

TEST_F(CachedScreenSessionStoreTest,
       RetainRefusedWhenContentSharingIsDisabled) {
  SetContentSharingEnabled(false);

  EXPECT_FALSE(store().Retain(kDisplayId, NativePickerScreen(kSessionId)));

  EXPECT_THAT(session_factory_.retain_calls(), IsEmpty());
  EXPECT_FALSE(store().Get(kDisplayId));
  EXPECT_THAT(store().GetCachedDisplayIds(), IsEmpty());
}

TEST_F(CachedScreenSessionStoreTest,
       DisablingContentSharingImmediatelyReleasesCachedSessions) {
  ASSERT_TRUE(store().Retain(kDisplayId, NativePickerScreen(kSessionId)));
  ASSERT_TRUE(
      store().Retain(kOtherDisplayId, NativePickerScreen(kOtherSessionId)));

  SetContentSharingEnabled(false);

  EXPECT_THAT(session_factory_.released_session_ids(),
              UnorderedElementsAre(kSessionId, kOtherSessionId));
  EXPECT_FALSE(store().Get(kDisplayId));
  EXPECT_FALSE(store().Get(kOtherDisplayId));
  EXPECT_THAT(store().GetCachedDisplayIds(), IsEmpty());

  // Re-enabling content sharing leaves the cleared store empty until a new
  // session is retained.
  SetContentSharingEnabled(true);
  EXPECT_THAT(store().GetCachedDisplayIds(), IsEmpty());
  EXPECT_TRUE(store().Retain(kDisplayId, NativePickerScreen(kSessionId)));
}

}  // namespace
