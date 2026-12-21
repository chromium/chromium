// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.AdditionalMatchers.aryEq;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.content.Intent;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;

import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.browser.app.bookmarks.BookmarkActivity;
import org.chromium.chrome.browser.app.bookmarks.BookmarkEditActivity;
import org.chromium.chrome.browser.app.bookmarks.BookmarkFolderPickerActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileResolver;
import org.chromium.chrome.browser.profiles.ProfileResolverJni;
import org.chromium.chrome.browser.profiles.ProfileTokenUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tabmodel.AsyncTabCreationParams;
import org.chromium.chrome.browser.tabmodel.AsyncTabLauncher;
import org.chromium.chrome.browser.tabmodel.AsyncTabLauncherFactory;
import org.chromium.chrome.browser.url_constants.ExtensionsUrlOverrideRegistry;
import org.chromium.chrome.browser.url_constants.UrlConstantResolver;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkType;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.TestActivity;

/** Unit tests for {@link BookmarkManagerOpener}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BookmarkManagerOpenerTest {
    private static final byte[] PROFILE_TOKEN =
            new byte[] {0x0a, 0x07, 'D', 'e', 'f', 'a', 'u', 'l', 't'};

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Tab mCurrentTab;
    @Mock private Profile mProfile;
    @Mock private Profile mOriginalProfile;
    @Mock private ProfileResolver.Natives mProfileResolverNatives;
    @Mock private AsyncTabLauncher mAsyncTabLauncher;
    @Mock private AsyncTabLauncherFactory mAsyncTabLauncherFactory;

    @Captor private ArgumentCaptor<AsyncTabCreationParams> mAsyncTabCreationParamsCaptor;

    private Activity mActivity;
    private final BookmarkManagerOpener mBookmarkManagerOpener = new BookmarkManagerOpenerImpl();

    @Before
    public void setUp() {
        UserPrefs.setPrefServiceForTesting(mOriginalProfile, PrefService.createForTesting());
        ProfileResolverJni.setInstanceForTesting(mProfileResolverNatives);
        when(mProfile.getBaseName()).thenReturn("Default");
        doReturn(mOriginalProfile).when(mProfile).getOriginalProfile();
        when(mAsyncTabLauncherFactory.create(anyBoolean(), any())).thenReturn(mAsyncTabLauncher);
        ServiceLoaderUtil.setInstanceForTesting(
                AsyncTabLauncherFactory.class, mAsyncTabLauncherFactory);
        mActivityScenarioRule.getScenario().onActivity(this::onActivity);
    }

    private void onActivity(Activity activity) {
        mActivity = activity;
    }

    @After
    public void tearDown() {
        ExtensionsUrlOverrideRegistry.resetRegistry();
    }

    /** Asserts that {@code intent} carries the token for {@link #mProfile}. */
    private void assertIntentHasProfileToken(Intent intent) {
        assertTrue(ProfileTokenUtils.hasProfileToken(intent));
        ProfileTokenUtils.retrieveProfileFromIntent(intent, profile -> {});
        // A missing or malformed token short-circuits before reaching the resolver.
        verify(mProfileResolverNatives).resolveProfileFromBytes(aryEq(PROFILE_TOKEN), any());
    }

    @Test
    public void testReopeningBookmarkManagerRecordsMetric() {
        BookmarkUtils.setLastUsedUrl(mProfile, "https://test.com");
        UserActionTester userActionTester = new UserActionTester();

        mBookmarkManagerOpener.showBookmarkManager(
                mActivity, mCurrentTab, mProfile, /* folderId= */ null);
        assertEquals(
                1,
                userActionTester.getActionCount(
                        "MobileBookmarkManagerReopenBookmarksInSameSession"));
    }

    @Test
    public void testShowBookmarkManagerInTabPreservesParentTabAndFolder() {
        int parentTabId = 42;
        doReturn(parentTabId).when(mCurrentTab).getId();
        BookmarkUtils.setLastUsedUrl(mProfile, "chrome-native://bookmarks/folder/3");
        BookmarkManagerOpenerImpl opener = new BookmarkManagerOpenerImpl();

        opener.showBookmarkManager(mActivity, mCurrentTab, mProfile, /* folderId= */ null);
        Intent phoneIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(phoneIntent);
        assertEquals(
                parentTabId,
                phoneIntent.getIntExtra(
                        BrowserIntentUtils.EXTRA_PARENT_TAB_ID, Tab.INVALID_TAB_ID));

        doReturn(true).when(mProfile).isOffTheRecord();
        opener.showBookmarkManagerInTab(
                mActivity, mProfile, parentTabId, mActivity.getComponentName());
        AsyncTabCreationParams params =
                captureLaunchedAsyncTab(/* incognito= */ true, parentTabId);
        assertEquals("chrome-native://bookmarks/folder/3", params.getLoadUrlParams().getUrl());
        assertEquals(mActivity.getComponentName(), params.getComponentName());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testShowBookmarkManagerOnTablet_withCurrentTab_launchesAsyncTab() {
        doReturn(7).when(mCurrentTab).getId();
        doReturn(true).when(mProfile).isOffTheRecord();
        BookmarkUtils.setLastUsedUrl(mProfile, "chrome-native://bookmarks/folder/3");

        mBookmarkManagerOpener.showBookmarkManager(
                mActivity, mCurrentTab, mProfile, /* folderId= */ null);

        AsyncTabCreationParams params =
                captureLaunchedAsyncTab(/* incognito= */ true, /* parentTabId= */ 7);
        assertEquals("chrome-native://bookmarks/folder/3", params.getLoadUrlParams().getUrl());
        assertEquals(mActivity.getComponentName(), params.getComponentName());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testShowBookmarkManagerOnTablet_withNullTab_launchesAsyncTab() {
        mBookmarkManagerOpener.showBookmarkManager(
                mActivity, /* tab= */ null, mProfile, /* folderId= */ null);

        AsyncTabCreationParams params =
                captureLaunchedAsyncTab(/* incognito= */ false, Tab.INVALID_TAB_ID);
        assertEquals(UrlConstants.BOOKMARKS_NATIVE_URL, params.getLoadUrlParams().getUrl());
        assertEquals(mActivity.getComponentName(), params.getComponentName());
    }

    @Test
    public void testShowBookmarkManager_addsProfileTokenToIntent() {
        mBookmarkManagerOpener.showBookmarkManager(
                mActivity, mCurrentTab, mProfile, /* folderId= */ null);

        Intent intent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(intent);
        assertNotNull(intent.getComponent());
        assertEquals(BookmarkActivity.class.getName(), intent.getComponent().getClassName());
        assertIntentHasProfileToken(intent);
    }

    @Test
    public void testStartEditActivity_addsProfileTokenToIntent() {
        BookmarkId bookmarkId = new BookmarkId(/* id= */ 1, BookmarkType.NORMAL);
        mBookmarkManagerOpener.startEditActivity(mActivity, mProfile, bookmarkId);

        Intent intent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(intent);
        assertNotNull(intent.getComponent());
        assertEquals(BookmarkEditActivity.class.getName(), intent.getComponent().getClassName());
        assertIntentHasProfileToken(intent);
    }

    @Test
    public void testStartFolderPickerActivity_addsProfileTokenToIntent() {
        BookmarkId bookmarkId = new BookmarkId(/* id= */ 1, BookmarkType.NORMAL);
        mBookmarkManagerOpener.startFolderPickerActivity(mActivity, mProfile, bookmarkId);

        Intent intent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(intent);
        assertNotNull(intent.getComponent());
        assertEquals(
                BookmarkFolderPickerActivity.class.getName(), intent.getComponent().getClassName());
        assertIntentHasProfileToken(intent);
    }
    @Test
    @EnableFeatures(ChromeFeatureList.USE_WEB_UI_BOOKMARKS_ANDROID)
    public void testShowBookmarkManager_webUiEnabled_opensInTabOnPhone() {
        BookmarkManagerOpenerImpl.setWebUiBookmarksBuildEnabledForTesting(true);
        doReturn(7).when(mCurrentTab).getId();

        mBookmarkManagerOpener.showBookmarkManager(
                mActivity, mCurrentTab, mProfile, /* folderId= */ null);

        AsyncTabCreationParams params =
                captureLaunchedAsyncTab(/* incognito= */ false, /* parentTabId= */ 7);
        assertEquals(mActivity.getComponentName(), params.getComponentName());
        assertEquals(
                UrlConstantResolver.getOriginalBookmarksUrl(), params.getLoadUrlParams().getUrl());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.USE_WEB_UI_BOOKMARKS_ANDROID)
    public void testShowBookmarkManager_webUiFeatureDisabled_staysNativeOnPhone() {
        BookmarkManagerOpenerImpl.setWebUiBookmarksBuildEnabledForTesting(true);

        mBookmarkManagerOpener.showBookmarkManager(
                mActivity, mCurrentTab, mProfile, /* folderId= */ null);

        Intent intent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(intent);
        assertNotNull(intent.getComponent());
        assertEquals(BookmarkActivity.class.getName(), intent.getComponent().getClassName());
        assertEquals(UrlConstantResolver.getOriginalNativeBookmarksUrl(), intent.getDataString());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.USE_WEB_UI_BOOKMARKS_ANDROID)
    public void testShowBookmarkManager_webUiBuildDisabled_staysNativeOnPhone() {
        BookmarkManagerOpenerImpl.setWebUiBookmarksBuildEnabledForTesting(false);

        mBookmarkManagerOpener.showBookmarkManager(
                mActivity, mCurrentTab, mProfile, /* folderId= */ null);

        Intent intent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(intent);
        assertNotNull(intent.getComponent());
        assertEquals(BookmarkActivity.class.getName(), intent.getComponent().getClassName());
        assertEquals(UrlConstantResolver.getOriginalNativeBookmarksUrl(), intent.getDataString());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.USE_WEB_UI_BOOKMARKS_ANDROID)
    public void testShowBookmarkManager_webUiEnabled_opensInTabOnTabletAndIncognito() {
        BookmarkManagerOpenerImpl.setWebUiBookmarksBuildEnabledForTesting(true);
        doReturn(true).when(mProfile).isOffTheRecord();
        doReturn(11).when(mCurrentTab).getId();

        mBookmarkManagerOpener.showBookmarkManager(
                mActivity, mCurrentTab, mProfile, /* folderId= */ null);

        AsyncTabCreationParams params =
                captureLaunchedAsyncTab(/* incognito= */ true, /* parentTabId= */ 11);
        assertEquals(mActivity.getComponentName(), params.getComponentName());
        assertEquals(
                UrlConstantResolver.getOriginalBookmarksUrl(), params.getLoadUrlParams().getUrl());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_LAYOUT,
        ChromeFeatureList.USE_WEB_UI_BOOKMARKS_ANDROID
    })
    public void testBookmarkActivityShouldSwapToTab_skippedWhenWebUiEnabled() {
        BookmarkManagerOpenerImpl.setWebUiBookmarksBuildEnabledForTesting(true);
        assertFalse(BookmarkActivity.shouldSwapToTab(/* isTabletDisplay= */ true));

        BookmarkManagerOpenerImpl.setWebUiBookmarksBuildEnabledForTesting(false);
        assertTrue(BookmarkActivity.shouldSwapToTab(/* isTabletDisplay= */ true));
        assertFalse(BookmarkActivity.shouldSwapToTab(/* isTabletDisplay= */ false));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.USE_WEB_UI_BOOKMARKS_ANDROID)
    public void testShowBookmarkManager_webUiEnabled_readingListOpensNativeActivity() {
        BookmarkManagerOpenerImpl.setWebUiBookmarksBuildEnabledForTesting(true);
        BookmarkId readingListId = new BookmarkId(/* id= */ 0, BookmarkType.READING_LIST);

        mBookmarkManagerOpener.showBookmarkManager(mActivity, mCurrentTab, mProfile, readingListId);

        Intent intent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(intent);
        assertNotNull(intent.getComponent());
        assertEquals(BookmarkActivity.class.getName(), intent.getComponent().getClassName());
        assertEquals("chrome-native://bookmarks/folder/r0", intent.getDataString());
        assertIntentHasProfileToken(intent);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.USE_WEB_UI_BOOKMARKS_ANDROID)
    public void testShowBookmarkManager_webUiEnabled_readingListOnTabletOpensNativeActivity() {
        BookmarkManagerOpenerImpl.setWebUiBookmarksBuildEnabledForTesting(true);
        BookmarkId readingListId = new BookmarkId(/* id= */ 0, BookmarkType.READING_LIST);

        mBookmarkManagerOpener.showBookmarkManager(mActivity, mCurrentTab, mProfile, readingListId);

        Intent intent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(intent);
        assertNotNull(intent.getComponent());
        assertEquals(BookmarkActivity.class.getName(), intent.getComponent().getClassName());
        assertEquals("chrome-native://bookmarks/folder/r0", intent.getDataString());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.USE_WEB_UI_BOOKMARKS_ANDROID)
    public void testShowBookmarkManager_webUiEnabled_ignoresStaleLastUsedUrlAndNativeMetric() {
        BookmarkManagerOpenerImpl.setWebUiBookmarksBuildEnabledForTesting(true);
        UserActionTester userActionTester = new UserActionTester();

        // Stale native folder pref is ignored so WebUI opens its default folder and does not
        // record the native reopen metric.
        BookmarkUtils.setLastUsedUrl(mProfile, "chrome-native://bookmarks/folder/3");
        mBookmarkManagerOpener.showBookmarkManager(
                mActivity, mCurrentTab, mProfile, /* folderId= */ null);
        AsyncTabCreationParams folderParams =
                captureLaunchedAsyncTab(/* incognito= */ false, /* parentTabId= */ 0);
        assertEquals(mActivity.getComponentName(), folderParams.getComponentName());
        assertEquals(
                UrlConstantResolver.getOriginalBookmarksUrl(),
                folderParams.getLoadUrlParams().getUrl());

        BookmarkUtils.setLastUsedUrl(mProfile, "chrome-native://bookmarks/folder/r0");
        mBookmarkManagerOpener.showBookmarkManager(
                mActivity, mCurrentTab, mProfile, /* folderId= */ null);
        AsyncTabCreationParams readingListParams =
                captureLaunchedAsyncTab(/* incognito= */ false, /* parentTabId= */ 0);
        assertEquals(mActivity.getComponentName(), readingListParams.getComponentName());
        assertEquals(
                UrlConstantResolver.getOriginalBookmarksUrl(),
                readingListParams.getLoadUrlParams().getUrl());
        assertEquals(
                0,
                userActionTester.getActionCount(
                        "MobileBookmarkManagerReopenBookmarksInSameSession"));

        // Preserved native Reading List pref stays readable for ReadingListBackPressHandler.
        assertEquals(
                "chrome-native://bookmarks/folder/r0",
                mBookmarkManagerOpener.getLastUsedUrl(mProfile));

        // Opening Reading List still routes through the native UI and records the reopen action.
        mBookmarkManagerOpener.showBookmarkManager(
                mActivity,
                mCurrentTab,
                mProfile,
                new BookmarkId(/* id= */ 0, BookmarkType.READING_LIST));
        assertEquals(
                1,
                userActionTester.getActionCount(
                        "MobileBookmarkManagerReopenBookmarksInSameSession"));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.USE_WEB_UI_BOOKMARKS_ANDROID)
    public void testShowBookmarkManager_webUiEnabled_normalFolderIdAppendsQueryParam() {
        BookmarkManagerOpenerImpl.setWebUiBookmarksBuildEnabledForTesting(true);
        BookmarkId folderId = new BookmarkId(/* id= */ 42, BookmarkType.NORMAL);

        mBookmarkManagerOpener.showBookmarkManager(mActivity, mCurrentTab, mProfile, folderId);

        AsyncTabCreationParams params =
                captureLaunchedAsyncTab(/* incognito= */ false, /* parentTabId= */ 0);
        assertEquals(mActivity.getComponentName(), params.getComponentName());
        assertEquals(
                UrlConstantResolver.getOriginalBookmarksUrl() + "?id=42",
                params.getLoadUrlParams().getUrl());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.USE_WEB_UI_BOOKMARKS_ANDROID)
    public void testShowBookmarkManager_webUiEnabled_nonNormalOrZeroFolderIdFallsBackToRoot() {
        BookmarkManagerOpenerImpl.setWebUiBookmarksBuildEnabledForTesting(true);
        mBookmarkManagerOpener.showBookmarkManager(
                mActivity,
                mCurrentTab,
                mProfile,
                new BookmarkId(/* id= */ 42, BookmarkType.PARTNER));
        assertEquals(
                UrlConstantResolver.getOriginalBookmarksUrl(),
                captureLaunchedAsyncTab(/* incognito= */ false, /* parentTabId= */ 0)
                        .getLoadUrlParams()
                        .getUrl());

        mBookmarkManagerOpener.showBookmarkManager(
                mActivity,
                mCurrentTab,
                mProfile,
                new BookmarkId(/* id= */ 0, BookmarkType.NORMAL));
        assertEquals(
                UrlConstantResolver.getOriginalBookmarksUrl(),
                captureLaunchedAsyncTab(/* incognito= */ false, /* parentTabId= */ 0)
                        .getLoadUrlParams()
                        .getUrl());

        mBookmarkManagerOpener.showBookmarkManager(
                mActivity,
                mCurrentTab,
                mProfile,
                new BookmarkId(BookmarkId.INVALID_ID, BookmarkType.NORMAL));
        assertEquals(
                UrlConstantResolver.getOriginalBookmarksUrl(),
                captureLaunchedAsyncTab(/* incognito= */ false, /* parentTabId= */ 0)
                        .getLoadUrlParams()
                        .getUrl());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.USE_WEB_UI_BOOKMARKS_ANDROID,
        ChromeFeatureList.CHROME_NATIVE_URL_OVERRIDING
    })
    public void testShowBookmarkManager_webUiEnabled_respectsExtensionOverride() {
        BookmarkManagerOpenerImpl.setWebUiBookmarksBuildEnabledForTesting(true);
        ExtensionsUrlOverrideRegistry.setBookmarksPageOverrideEnabled(true);
        BookmarkId folderId = new BookmarkId(/* id= */ 42, BookmarkType.NORMAL);

        mBookmarkManagerOpener.showBookmarkManager(mActivity, mCurrentTab, mProfile, folderId);

        AsyncTabCreationParams params =
                captureLaunchedAsyncTab(/* incognito= */ false, /* parentTabId= */ 0);
        assertEquals(mActivity.getComponentName(), params.getComponentName());
        assertEquals(
                UrlConstantResolver.getOriginalBookmarksUrl(), params.getLoadUrlParams().getUrl());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.USE_WEB_UI_BOOKMARKS_ANDROID,
        ChromeFeatureList.CHROME_NATIVE_URL_OVERRIDING
    })
    public void testShowBookmarkManager_webUiEnabled_readingListPrecedesExtensionOverride() {
        BookmarkManagerOpenerImpl.setWebUiBookmarksBuildEnabledForTesting(true);
        ExtensionsUrlOverrideRegistry.setBookmarksPageOverrideEnabled(true);
        BookmarkId readingListId = new BookmarkId(/* id= */ 0, BookmarkType.READING_LIST);

        mBookmarkManagerOpener.showBookmarkManager(mActivity, mCurrentTab, mProfile, readingListId);

        Intent intent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(intent);
        assertNotNull(intent.getComponent());
        assertEquals(BookmarkActivity.class.getName(), intent.getComponent().getClassName());
        assertEquals("chrome-native://bookmarks/folder/r0", intent.getDataString());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.USE_WEB_UI_BOOKMARKS_ANDROID,
        ChromeFeatureList.CHROME_NATIVE_URL_OVERRIDING
    })
    public void testShowBookmarkManager_webUiEnabled_incognitoExtensionOverrideUsesOtrFlag() {
        BookmarkManagerOpenerImpl.setWebUiBookmarksBuildEnabledForTesting(true);
        doReturn(true).when(mProfile).isOffTheRecord();
        BookmarkId folderId = new BookmarkId(/* id= */ 42, BookmarkType.NORMAL);

        // Regular override alone does not apply to OTR profiles, so `?id=42` is preserved.
        ExtensionsUrlOverrideRegistry.setBookmarksPageOverrideEnabled(true);
        mBookmarkManagerOpener.showBookmarkManager(mActivity, mCurrentTab, mProfile, folderId);
        assertEquals(
                UrlConstantResolver.getOriginalBookmarksUrl() + "?id=42",
                captureLaunchedAsyncTab(/* incognito= */ true, /* parentTabId= */ 0)
                        .getLoadUrlParams()
                        .getUrl());

        // Incognito override applies to OTR profiles and drops `?id=42`.
        ExtensionsUrlOverrideRegistry.setIncognitoBookmarksPageOverrideEnabled(true);
        mBookmarkManagerOpener.showBookmarkManager(mActivity, mCurrentTab, mProfile, folderId);
        assertEquals(
                UrlConstantResolver.getOriginalBookmarksUrl(),
                captureLaunchedAsyncTab(/* incognito= */ true, /* parentTabId= */ 0)
                        .getLoadUrlParams()
                        .getUrl());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.USE_WEB_UI_BOOKMARKS_ANDROID)
    @DisableFeatures(ChromeFeatureList.CHROME_NATIVE_URL_OVERRIDING)
    public void testShowBookmarkManager_overrideFeatureDisabled_preservesFolderId() {
        BookmarkManagerOpenerImpl.setWebUiBookmarksBuildEnabledForTesting(true);
        ExtensionsUrlOverrideRegistry.setBookmarksPageOverrideEnabled(true);
        BookmarkId folderId = new BookmarkId(/* id= */ 42, BookmarkType.NORMAL);

        mBookmarkManagerOpener.showBookmarkManager(mActivity, mCurrentTab, mProfile, folderId);

        AsyncTabCreationParams params =
                captureLaunchedAsyncTab(/* incognito= */ false, /* parentTabId= */ 0);
        assertEquals(
                UrlConstantResolver.getOriginalBookmarksUrl() + "?id=42",
                params.getLoadUrlParams().getUrl());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.USE_WEB_UI_BOOKMARKS_ANDROID)
    @EnableFeatures(ChromeFeatureList.CHROME_NATIVE_URL_OVERRIDING)
    public void testShowBookmarkManager_webUiDisabled_extensionOverrideWithReadingList() {
        BookmarkManagerOpenerImpl.setWebUiBookmarksBuildEnabledForTesting(true);
        ExtensionsUrlOverrideRegistry.setBookmarksPageOverrideEnabled(true);
        BookmarkId readingListId = new BookmarkId(/* id= */ 0, BookmarkType.READING_LIST);

        mBookmarkManagerOpener.showBookmarkManager(mActivity, mCurrentTab, mProfile, readingListId);

        Intent intent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(intent);
        assertNotNull(intent.getComponent());
        assertEquals(BookmarkActivity.class.getName(), intent.getComponent().getClassName());
        assertEquals(UrlConstantResolver.getOriginalBookmarksUrl(), intent.getDataString());
    }

    @Test
    @DisableFeatures({
        ChromeFeatureList.USE_WEB_UI_BOOKMARKS_ANDROID,
        ChromeFeatureList.CHROME_NATIVE_URL_OVERRIDING
    })
    public void testShowBookmarkManager_webUiDisabled_overrideFeatureDisabled_preservesFolderId() {
        BookmarkManagerOpenerImpl.setWebUiBookmarksBuildEnabledForTesting(true);
        ExtensionsUrlOverrideRegistry.setBookmarksPageOverrideEnabled(true);
        BookmarkId folderId = new BookmarkId(/* id= */ 42, BookmarkType.NORMAL);

        mBookmarkManagerOpener.showBookmarkManager(mActivity, mCurrentTab, mProfile, folderId);

        Intent intent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(intent);
        assertNotNull(intent.getComponent());
        assertEquals(BookmarkActivity.class.getName(), intent.getComponent().getClassName());
        assertEquals("chrome-native://bookmarks/folder/42", intent.getDataString());
    }

    private AsyncTabCreationParams captureLaunchedAsyncTab(boolean incognito, int parentTabId) {
        verify(mAsyncTabLauncherFactory).create(incognito, mActivity);
        verify(mAsyncTabLauncher)
                .launchNewTab(
                        mAsyncTabCreationParamsCaptor.capture(),
                        eq(TabLaunchType.FROM_CHROME_UI),
                        eq(parentTabId));
        AsyncTabCreationParams params = mAsyncTabCreationParamsCaptor.getValue();
        clearInvocations(mAsyncTabLauncherFactory, mAsyncTabLauncher);
        return params;
    }
}
