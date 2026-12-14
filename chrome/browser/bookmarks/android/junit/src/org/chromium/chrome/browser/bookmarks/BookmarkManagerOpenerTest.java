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
import static org.mockito.ArgumentMatchers.eq;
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
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;

import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.browser.IntentRecordingActivity;
import org.chromium.chrome.browser.app.bookmarks.BookmarkActivity;
import org.chromium.chrome.browser.app.bookmarks.BookmarkEditActivity;
import org.chromium.chrome.browser.app.bookmarks.BookmarkFolderPickerActivity;
import org.chromium.chrome.browser.app.tabmodel.AsyncTabParamsManagerSingleton;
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
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.TestActivity;

/** Unit tests for {@link BookmarkManagerOpener}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BookmarkManagerOpenerTest {
    private static final byte[] PROFILE_TOKEN = new byte[] {1, 2, 3};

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
        when(mProfileResolverNatives.tokenizeProfileToBytes(mProfile)).thenReturn(PROFILE_TOKEN);
        doReturn(mOriginalProfile).when(mProfile).getOriginalProfile();
        mActivityScenarioRule.getScenario().onActivity(this::onActivity);
    }

    private void onActivity(Activity activity) {
        mActivity = activity;
    }

    @After
    public void tearDown() {
        AsyncTabParamsManagerSingleton.getInstance().getAsyncTabParams().clear();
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
        IntentRecordingActivity bookmarkActivity = buildIntentRecordingActivity();
        opener.showBookmarkManagerInTab(
                bookmarkActivity, mProfile, parentTabId, mActivity.getComponentName());
        Intent tabIntent = getActivityStartedIntent(bookmarkActivity);
        assertEquals("chrome-native://bookmarks/folder/3", tabIntent.getDataString());
        assertEquals(
                parentTabId,
                tabIntent.getIntExtra(BrowserIntentUtils.EXTRA_PARENT_TAB_ID, Tab.INVALID_TAB_ID));
        assertTrue(
                tabIntent.getBooleanExtra(
                        BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB,
                        /* defaultValue= */ false));
        assertEquals(mActivity.getComponentName(), tabIntent.getComponent());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testShowBookmarkManagerOnTablet_withCurrentTab_startsActivityFromActivity() {
        doReturn(7).when(mCurrentTab).getId();
        IntentRecordingActivity activity = buildIntentRecordingActivity();

        mBookmarkManagerOpener.showBookmarkManager(
                activity, mCurrentTab, mProfile, /* folderId= */ null);

        Intent intent = getActivityStartedIntent(activity);
        assertEquals(activity.getComponentName(), intent.getComponent());
        assertEquals(
                7, intent.getIntExtra(BrowserIntentUtils.EXTRA_PARENT_TAB_ID, Tab.INVALID_TAB_ID));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testShowBookmarkManagerOnTablet_withNullTab_startsActivityFromActivity() {
        IntentRecordingActivity activity = buildIntentRecordingActivity();

        mBookmarkManagerOpener.showBookmarkManager(
                activity, /* tab= */ null, mProfile, /* folderId= */ null);

        Intent intent = getActivityStartedIntent(activity);
        assertEquals(activity.getComponentName(), intent.getComponent());
        assertEquals(
                Tab.INVALID_TAB_ID, intent.getIntExtra(BrowserIntentUtils.EXTRA_PARENT_TAB_ID, 0));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testShowBookmarkManagerOnTablet_delegatesToAsyncTabLauncherFactory() {
        int parentTabId = 42;
        doReturn(parentTabId).when(mCurrentTab).getId();
        doReturn(true).when(mProfile).isOffTheRecord();
        BookmarkUtils.setLastUsedUrl(mProfile, "chrome-native://bookmarks/folder/3");
        when(mAsyncTabLauncherFactory.create(/* incognito= */ true, mActivity))
                .thenReturn(mAsyncTabLauncher);
        ServiceLoaderUtil.setInstanceForTesting(
                AsyncTabLauncherFactory.class, mAsyncTabLauncherFactory);

        mBookmarkManagerOpener.showBookmarkManager(
                mActivity, mCurrentTab, mProfile, /* folderId= */ null);

        verify(mAsyncTabLauncher)
                .launchNewTab(
                        mAsyncTabCreationParamsCaptor.capture(),
                        eq(TabLaunchType.FROM_CHROME_UI),
                        eq(parentTabId));
        assertEquals(
                "chrome-native://bookmarks/folder/3",
                mAsyncTabCreationParamsCaptor.getValue().getLoadUrlParams().getUrl());
        assertEquals(
                mActivity.getComponentName(),
                mAsyncTabCreationParamsCaptor.getValue().getComponentName());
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
        IntentRecordingActivity activity = buildIntentRecordingActivity();

        mBookmarkManagerOpener.showBookmarkManager(
                activity, mCurrentTab, mProfile, /* folderId= */ null);

        Intent intent = getActivityStartedIntent(activity);
        assertEquals(activity.getComponentName(), intent.getComponent());
        assertEquals(
                7, intent.getIntExtra(BrowserIntentUtils.EXTRA_PARENT_TAB_ID, Tab.INVALID_TAB_ID));
        assertEquals(UrlConstantResolver.getOriginalBookmarksUrl(), intent.getDataString());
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
        IntentRecordingActivity activity = buildIntentRecordingActivity();

        mBookmarkManagerOpener.showBookmarkManager(
                activity, mCurrentTab, mProfile, /* folderId= */ null);

        Intent intent = getActivityStartedIntent(activity);
        assertEquals(activity.getComponentName(), intent.getComponent());
        assertEquals(
                11, intent.getIntExtra(BrowserIntentUtils.EXTRA_PARENT_TAB_ID, Tab.INVALID_TAB_ID));
        assertTrue(
                intent.getBooleanExtra(
                        BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB,
                        /* defaultValue= */ false));
        assertEquals(UrlConstantResolver.getOriginalBookmarksUrl(), intent.getDataString());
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
        IntentRecordingActivity folderActivity = buildIntentRecordingActivity();
        mBookmarkManagerOpener.showBookmarkManager(
                folderActivity, mCurrentTab, mProfile, /* folderId= */ null);
        Intent folderIntent = getActivityStartedIntent(folderActivity);
        assertEquals(folderActivity.getComponentName(), folderIntent.getComponent());
        assertEquals(UrlConstantResolver.getOriginalBookmarksUrl(), folderIntent.getDataString());

        BookmarkUtils.setLastUsedUrl(mProfile, "chrome-native://bookmarks/folder/r0");
        IntentRecordingActivity readingListActivity = buildIntentRecordingActivity();
        mBookmarkManagerOpener.showBookmarkManager(
                readingListActivity, mCurrentTab, mProfile, /* folderId= */ null);
        Intent readingListIntent = getActivityStartedIntent(readingListActivity);
        assertEquals(readingListActivity.getComponentName(), readingListIntent.getComponent());
        assertEquals(
                UrlConstantResolver.getOriginalBookmarksUrl(), readingListIntent.getDataString());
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
        IntentRecordingActivity activity = buildIntentRecordingActivity();
        BookmarkId folderId = new BookmarkId(/* id= */ 42, BookmarkType.NORMAL);

        mBookmarkManagerOpener.showBookmarkManager(activity, mCurrentTab, mProfile, folderId);

        Intent intent = getActivityStartedIntent(activity);
        assertEquals(activity.getComponentName(), intent.getComponent());
        assertEquals(
                UrlConstantResolver.getOriginalBookmarksUrl() + "?id=42", intent.getDataString());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.USE_WEB_UI_BOOKMARKS_ANDROID)
    public void testShowBookmarkManager_webUiEnabled_nonNormalOrZeroFolderIdFallsBackToRoot() {
        BookmarkManagerOpenerImpl.setWebUiBookmarksBuildEnabledForTesting(true);
        IntentRecordingActivity partnerActivity = buildIntentRecordingActivity();
        mBookmarkManagerOpener.showBookmarkManager(
                partnerActivity,
                mCurrentTab,
                mProfile,
                new BookmarkId(/* id= */ 42, BookmarkType.PARTNER));
        assertEquals(
                UrlConstantResolver.getOriginalBookmarksUrl(),
                getActivityStartedIntent(partnerActivity).getDataString());

        IntentRecordingActivity rootActivity = buildIntentRecordingActivity();
        mBookmarkManagerOpener.showBookmarkManager(
                rootActivity,
                mCurrentTab,
                mProfile,
                new BookmarkId(/* id= */ 0, BookmarkType.NORMAL));
        assertEquals(
                UrlConstantResolver.getOriginalBookmarksUrl(),
                getActivityStartedIntent(rootActivity).getDataString());

        IntentRecordingActivity invalidActivity = buildIntentRecordingActivity();
        mBookmarkManagerOpener.showBookmarkManager(
                invalidActivity,
                mCurrentTab,
                mProfile,
                new BookmarkId(BookmarkId.INVALID_ID, BookmarkType.NORMAL));
        assertEquals(
                UrlConstantResolver.getOriginalBookmarksUrl(),
                getActivityStartedIntent(invalidActivity).getDataString());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.USE_WEB_UI_BOOKMARKS_ANDROID,
        ChromeFeatureList.CHROME_NATIVE_URL_OVERRIDING
    })
    public void testShowBookmarkManager_webUiEnabled_respectsExtensionOverride() {
        BookmarkManagerOpenerImpl.setWebUiBookmarksBuildEnabledForTesting(true);
        ExtensionsUrlOverrideRegistry.setBookmarksPageOverrideEnabled(true);
        IntentRecordingActivity activity = buildIntentRecordingActivity();
        BookmarkId folderId = new BookmarkId(/* id= */ 42, BookmarkType.NORMAL);

        mBookmarkManagerOpener.showBookmarkManager(activity, mCurrentTab, mProfile, folderId);

        Intent intent = getActivityStartedIntent(activity);
        assertEquals(activity.getComponentName(), intent.getComponent());
        assertEquals(UrlConstantResolver.getOriginalBookmarksUrl(), intent.getDataString());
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
        IntentRecordingActivity regularOnlyActivity = buildIntentRecordingActivity();
        mBookmarkManagerOpener.showBookmarkManager(
                regularOnlyActivity, mCurrentTab, mProfile, folderId);
        assertEquals(
                UrlConstantResolver.getOriginalBookmarksUrl() + "?id=42",
                getActivityStartedIntent(regularOnlyActivity).getDataString());

        // Incognito override applies to OTR profiles and drops `?id=42`.
        ExtensionsUrlOverrideRegistry.setIncognitoBookmarksPageOverrideEnabled(true);
        IntentRecordingActivity incognitoOverrideActivity = buildIntentRecordingActivity();
        mBookmarkManagerOpener.showBookmarkManager(
                incognitoOverrideActivity, mCurrentTab, mProfile, folderId);
        assertEquals(
                UrlConstantResolver.getOriginalBookmarksUrl(),
                getActivityStartedIntent(incognitoOverrideActivity).getDataString());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.USE_WEB_UI_BOOKMARKS_ANDROID)
    @DisableFeatures(ChromeFeatureList.CHROME_NATIVE_URL_OVERRIDING)
    public void testShowBookmarkManager_overrideFeatureDisabled_preservesFolderId() {
        BookmarkManagerOpenerImpl.setWebUiBookmarksBuildEnabledForTesting(true);
        ExtensionsUrlOverrideRegistry.setBookmarksPageOverrideEnabled(true);
        IntentRecordingActivity activity = buildIntentRecordingActivity();
        BookmarkId folderId = new BookmarkId(/* id= */ 42, BookmarkType.NORMAL);

        mBookmarkManagerOpener.showBookmarkManager(activity, mCurrentTab, mProfile, folderId);

        Intent intent = getActivityStartedIntent(activity);
        assertEquals(
                UrlConstantResolver.getOriginalBookmarksUrl() + "?id=42", intent.getDataString());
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

    private static IntentRecordingActivity buildIntentRecordingActivity() {
        return Robolectric.buildActivity(IntentRecordingActivity.class).setup().get();
    }

    private static Intent getActivityStartedIntent(IntentRecordingActivity activity) {
        assertEquals(1, activity.getStartedIntents().size());
        return activity.getStartedIntents().get(0);
    }
}
