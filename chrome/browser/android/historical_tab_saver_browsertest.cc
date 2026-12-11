// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/historical_tab_saver.h"

#include "base/android/jni_android.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/tab/web_contents_state.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/android/tab_model/android_live_tab_context.h"
#include "chrome/test/base/android/android_browser_test.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/sessions/core/tab_restore_types.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"

namespace historical_tab_saver {

namespace {

class HistoricalTabSaverBrowserTest : public AndroidBrowserTest {
 protected:
  HistoricalTabSaverBrowserTest() = default;
  ~HistoricalTabSaverBrowserTest() override = default;

  void Navigate() {
    ASSERT_TRUE(content::NavigateToURL(
        GetActiveWebContents(),
        embedded_test_server()->GetURL("/android/google.html")));
  }

  content::WebContents* GetActiveWebContents() {
    return chrome_test_utils::GetActiveWebContents(this);
  }

  Profile* GetProfile() { return chrome_test_utils::GetProfile(this); }

 private:
  void SetUpOnMainThread() override {
    ASSERT_TRUE(embedded_test_server()->Start());
    PlatformBrowserTest::SetUpOnMainThread();
  }
};

}  // namespace

// ----- HistoricalTabSaver TESTS BEGIN -----

// Test WebContentsByteBuffer non-empty object creation.
IN_PROC_BROWSER_TEST_F(HistoricalTabSaverBrowserTest,
                       NonEmptyWebContentsByteBuffer) {
  JNIEnv* env = base::android::AttachCurrentThread();

  Navigate();
  base::android::ScopedJavaLocalRef<jobject> result =
      WebContentsState::GetContentsStateAsByteBuffer(env,
                                                     GetActiveWebContents());

  WebContentsStateByteBuffer web_contents_state =
      WebContentsStateByteBuffer(result, WebContentsState::kCurrentVersion);

  EXPECT_FALSE(web_contents_state.GetBuffer().empty());

  WebContentsStateByteBuffer* web_contents_state_ptr = &web_contents_state;
  auto native_contents = WebContentsState::RestoreContentsFromByteBuffer(
      GetProfile(), web_contents_state_ptr, true, false);

  ASSERT_TRUE(native_contents);
}

// Test ScopedWebContents::CreateForTab prefers a valid WebContentsState over a
// live WebContents, and falls back to the live WebContents for invalid state.
IN_PROC_BROWSER_TEST_F(HistoricalTabSaverBrowserTest,
                       ScopedWebContentsPrefersValidStateOverLiveWebContents) {
  JNIEnv* env = base::android::AttachCurrentThread();

  Navigate();
  TabAndroid* tab = TabAndroid::FromWebContents(GetActiveWebContents());
  ASSERT_TRUE(tab);
  ASSERT_TRUE(tab->web_contents());

  base::android::ScopedJavaLocalRef<jobject> result =
      WebContentsState::GetContentsStateAsByteBuffer(env,
                                                     GetActiveWebContents());
  WebContentsStateByteBuffer valid_state(result,
                                         WebContentsState::kCurrentVersion);

  auto restored_scoped = ScopedWebContents::CreateForTab(tab, &valid_state);
  ASSERT_TRUE(restored_scoped->web_contents());
  EXPECT_NE(restored_scoped->web_contents(), tab->web_contents());
  EXPECT_EQ(restored_scoped->web_contents()->GetLastCommittedURL(),
            GetActiveWebContents()->GetLastCommittedURL());

  WebContentsStateByteBuffer invalid_state(
      base::android::ScopedJavaLocalRef<jobject>(),
      WebContentsState::kInvalidBufferVersion);
  auto live_scoped = ScopedWebContents::CreateForTab(tab, &invalid_state);
  EXPECT_EQ(live_scoped->web_contents(), tab->web_contents());
}

class HistoricalTabSaverUndoReworkBrowserTest
    : public HistoricalTabSaverBrowserTest {
 protected:
  HistoricalTabSaverUndoReworkBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(
        chrome::android::kUndoableTabClosureRework);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Test CreateHistoricalTab attaches TabLookupFromWebContents for a temporary
// restored WebContents under kUndoableTabClosureRework so browser_id, pinned,
// and extra_data are preserved on the TabRestoreService entry.
IN_PROC_BROWSER_TEST_F(HistoricalTabSaverUndoReworkBrowserTest,
                       CreateHistoricalTabPreservesContextForRestoredState) {
  JNIEnv* env = base::android::AttachCurrentThread();

  Navigate();
  TabAndroid* tab = TabAndroid::FromWebContents(GetActiveWebContents());
  ASSERT_TRUE(tab);
  ASSERT_TRUE(tab->GetWindowId().is_valid());
  GetTabListInterface()->PinTab(tab->GetHandle());
  ASSERT_TRUE(tab->IsPinned());

  base::android::ScopedJavaLocalRef<jobject> result =
      WebContentsState::GetContentsStateAsByteBuffer(env,
                                                     GetActiveWebContents());
  WebContentsStateByteBuffer valid_state(result,
                                         WebContentsState::kCurrentVersion);

  std::optional<SessionID> entry_id =
      CreateHistoricalTabForTesting(tab, /*index=*/0, std::move(valid_state));
  ASSERT_TRUE(entry_id.has_value());

  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(GetProfile());
  ASSERT_TRUE(service);
  ASSERT_FALSE(service->entries().empty());
  const auto& entry = service->entries().front();
  ASSERT_EQ(entry->id, *entry_id);
  ASSERT_EQ(entry->type, sessions::tab_restore::Type::TAB);
  const auto& restored_tab =
      static_cast<const sessions::tab_restore::Tab&>(*entry);
  EXPECT_EQ(restored_tab.browser_id, tab->GetWindowId().id());
  EXPECT_TRUE(restored_tab.pinned);
  auto it = restored_tab.extra_data.find(kUndoOldTabIdKey);
  ASSERT_NE(it, restored_tab.extra_data.end());
  EXPECT_EQ(it->second, base::NumberToString(tab->GetAndroidId()));

  // The temporary restored WebContents above is destroyed on return. Saving
  // with an invalid state reuses the live `tab->web_contents()`, so
  // `CreateHistoricalTab()` must not remove its existing
  // `TabLookupFromWebContents` user data.
  WebContentsStateByteBuffer invalid_state(
      base::android::ScopedJavaLocalRef<jobject>(),
      WebContentsState::kInvalidBufferVersion);
  std::optional<SessionID> live_entry_id =
      CreateHistoricalTabForTesting(tab, /*index=*/0, std::move(invalid_state));
  ASSERT_TRUE(live_entry_id.has_value());
  ASSERT_TRUE(
      tabs::TabLookupFromWebContents::FromWebContents(tab->web_contents()));
  EXPECT_EQ(tabs::TabLookupFromWebContents::FromWebContents(tab->web_contents())
                ->model(),
            tab);
}

class HistoricalTabSaverUndoReworkDisabledBrowserTest
    : public HistoricalTabSaverBrowserTest {
 protected:
  HistoricalTabSaverUndoReworkDisabledBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(
        chrome::android::kUndoableTabClosureRework);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Test CreateHistoricalTab preserves legacy flag-off behavior by not attaching
// TabLookupFromWebContents to a temporary restored WebContents.
IN_PROC_BROWSER_TEST_F(HistoricalTabSaverUndoReworkDisabledBrowserTest,
                       CreateHistoricalTabSkipsTabLookupWhenReworkDisabled) {
  JNIEnv* env = base::android::AttachCurrentThread();

  Navigate();
  TabAndroid* tab = TabAndroid::FromWebContents(GetActiveWebContents());
  ASSERT_TRUE(tab);
  ASSERT_TRUE(tab->GetWindowId().is_valid());

  base::android::ScopedJavaLocalRef<jobject> result =
      WebContentsState::GetContentsStateAsByteBuffer(env,
                                                     GetActiveWebContents());
  WebContentsStateByteBuffer valid_state(result,
                                         WebContentsState::kCurrentVersion);

  std::optional<SessionID> entry_id =
      CreateHistoricalTabForTesting(tab, /*index=*/0, std::move(valid_state));
  ASSERT_TRUE(entry_id.has_value());

  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(GetProfile());
  ASSERT_TRUE(service);
  ASSERT_FALSE(service->entries().empty());
  const auto& entry = service->entries().front();
  ASSERT_EQ(entry->id, *entry_id);
  ASSERT_EQ(entry->type, sessions::tab_restore::Type::TAB);
  const auto& restored_tab =
      static_cast<const sessions::tab_restore::Tab&>(*entry);
  EXPECT_FALSE(
      SessionID::FromSerializedValue(restored_tab.browser_id).is_valid());
}

// Test DCHECK crash on null data WebContentsByteBuffer object.
IN_PROC_BROWSER_TEST_F(HistoricalTabSaverBrowserTest,
                       NullDataWebContentsByteBufferCrashCheck) {
#if DCHECK_IS_ON()
  JNIEnv* env = base::android::AttachCurrentThread();

  Navigate();
  base::android::ScopedJavaLocalRef<jobject> result =
      WebContentsState::GetContentsStateAsByteBuffer(env,
                                                     GetActiveWebContents());

  WebContentsStateByteBuffer web_contents_state =
      WebContentsStateByteBuffer(result, WebContentsState::kCurrentVersion);
  WebContentsStateByteBuffer* web_contents_state_ptr = &web_contents_state;

  ASSERT_DCHECK_DEATH_WITH(
      WebContentsState::RestoreContentsFromByteBuffer(
          GetProfile(), web_contents_state_ptr, true, false),
      "Check failed: data != nullptr (0x0 vs. nullptr)");
#endif
}

// Test DCHECK crash on empty size WebContentsByteBuffer object.
IN_PROC_BROWSER_TEST_F(HistoricalTabSaverBrowserTest,
                       EmptySizeWebContentsByteBufferCrashCheck) {
#if DCHECK_IS_ON()
  JNIEnv* env = base::android::AttachCurrentThread();

  Navigate();
  base::android::ScopedJavaLocalRef<jobject> result =
      WebContentsState::GetContentsStateAsByteBuffer(env,
                                                     GetActiveWebContents());

  WebContentsStateByteBuffer web_contents_state =
      WebContentsStateByteBuffer(result, WebContentsState::kCurrentVersion);
  WebContentsStateByteBuffer* web_contents_state_ptr = &web_contents_state;

  ASSERT_DCHECK_DEATH_WITH(
      WebContentsState::RestoreContentsFromByteBuffer(
          GetProfile(), web_contents_state_ptr, true, false),
      "Check failed: size > 0 (0 vs. 0)");
#endif
}

}  // namespace historical_tab_saver
