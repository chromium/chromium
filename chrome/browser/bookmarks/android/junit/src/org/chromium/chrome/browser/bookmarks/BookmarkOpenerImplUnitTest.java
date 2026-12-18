// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.content.ComponentName;
import android.content.Intent;
import android.os.Bundle;
import android.provider.Browser;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;

import org.chromium.base.IntentUtils;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager;
import org.chromium.chrome.browser.multiwindow.MultiWindowIntentDelegate;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkItem;
import org.chromium.components.bookmarks.BookmarkType;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.ui.base.PageTransition;
import org.chromium.url.GURL;

import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/** Unit tests for {@link BookmarkOpenerImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BookmarkOpenerImplUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private BookmarkBridge.Natives mBookmarkBridgeNatives;
    @Mock private BookmarkModel mBookmarkModel;
    @Mock private MultiInstanceManager mMultiInstanceManager;
    @Mock private MultiWindowIntentDelegate mMultiWindowIntentDelegate;
    @Mock private Profile mProfile;
    @Mock private Profile mOtrProfile;
    @Mock private Tab mTab;
    @Captor private ArgumentCaptor<LoadUrlParams> mLoadUrlParamsCaptor;

    private Activity mActivity;
    private Tab mCurrentTab;
    private BookmarkOpenerImpl mOpener;
    private BookmarkId mBookmarkId1;
    private BookmarkItem mBookmarkItem1;
    private BookmarkId mBookmarkId2;
    private BookmarkItem mBookmarkItem2;
    private BookmarkId mBookmarkId3;
    private BookmarkItem mBookmarkItem3;
    private BookmarkId mJavascriptBookmarkId;
    private BookmarkItem mJavascriptBookmarkItem;
    private BookmarkId mFolderId;
    private BookmarkId mNestedFolderId;
    private BookmarkItem mNestedFolderItem;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).get();

        mBookmarkId1 = new BookmarkId(1, BookmarkType.NORMAL);
        mBookmarkItem1 =
                new BookmarkItem(
                        mBookmarkId1,
                        "Title",
                        new GURL("https://example.com"),
                        /* isFolder= */ false,
                        /* parentId= */ null,
                        /* isEditable= */ true,
                        /* isManaged= */ false,
                        /* dateAdded= */ 0,
                        /* read= */ false,
                        /* dateLastOpened= */ 0,
                        /* isAccountBookmark= */ false);

        mBookmarkId2 = new BookmarkId(2, BookmarkType.NORMAL);
        mBookmarkItem2 =
                new BookmarkItem(
                        mBookmarkId2,
                        "Title 2",
                        new GURL("https://example2.com"),
                        /* isFolder= */ false,
                        /* parentId= */ null,
                        /* isEditable= */ true,
                        /* isManaged= */ false,
                        /* dateAdded= */ 0,
                        /* read= */ false,
                        /* dateLastOpened= */ 0,
                        /* isAccountBookmark= */ false);

        mBookmarkId3 = new BookmarkId(3, BookmarkType.NORMAL);
        mBookmarkItem3 =
                new BookmarkItem(
                        mBookmarkId3,
                        "Title 3",
                        new GURL("https://example3.com"),
                        /* isFolder= */ false,
                        /* parentId= */ null,
                        /* isEditable= */ true,
                        /* isManaged= */ false,
                        /* dateAdded= */ 0,
                        /* read= */ false,
                        /* dateLastOpened= */ 0,
                        /* isAccountBookmark= */ false);

        mFolderId = new BookmarkId(4, BookmarkType.NORMAL);
        mNestedFolderId = new BookmarkId(5, BookmarkType.NORMAL);
        mNestedFolderItem =
                new BookmarkItem(
                        mNestedFolderId,
                        "Nested Folder",
                        null,
                        /* isFolder= */ true,
                        mFolderId,
                        /* isEditable= */ true,
                        /* isManaged= */ false,
                        /* dateAdded= */ 0,
                        /* read= */ false,
                        /* dateLastOpened= */ 0,
                        /* isAccountBookmark= */ false);

        mJavascriptBookmarkId = new BookmarkId(6, BookmarkType.NORMAL);
        mJavascriptBookmarkItem =
                new BookmarkItem(
                        mJavascriptBookmarkId,
                        "Bookmarklet",
                        new GURL("javascript:void(document.title='Updated')"),
                        /* isFolder= */ false,
                        /* parentId= */ null,
                        /* isEditable= */ true,
                        /* isManaged= */ false,
                        /* dateAdded= */ 0,
                        /* read= */ false,
                        /* dateLastOpened= */ 0,
                        /* isAccountBookmark= */ false);

        BookmarkModel.setInstanceForTesting(mBookmarkModel);
        mCurrentTab = mTab;
        mOpener = createOpener();
    }

    private BookmarkOpenerImpl createOpener() {
        return new BookmarkOpenerImpl(
                () -> mProfile,
                mActivity,
                new ComponentName(mActivity, "TestActivity"),
                mMultiInstanceManager,
                () -> mCurrentTab);
    }

    private void stubBookmarks(BookmarkItem... items) {
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        for (BookmarkItem item : items) {
            when(mBookmarkModel.getBookmarkById(item.getId())).thenReturn(item);
        }
    }

    private void stubFolderWithChildren() {
        stubBookmarks(mBookmarkItem1, mBookmarkItem2, mBookmarkItem3, mNestedFolderItem);
        when(mBookmarkModel.getChildIds(mFolderId))
                .thenReturn(
                        Arrays.asList(mBookmarkId1, mBookmarkId2, mNestedFolderId, mBookmarkId3));
    }

    @Test
    public void testOpenBookmarkInCurrentTab() {
        stubBookmarks(mBookmarkItem1);
        assertTrue(mOpener.openBookmarkInCurrentTab(mBookmarkId1, false));

        Intent startedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(startedIntent);
    }

    @Test
    public void testOpenBookmarksInNewTabs() {
        stubBookmarks(mBookmarkItem1);
        assertTrue(
                mOpener.openBookmarksInNewTabs(
                        Collections.singletonList(mBookmarkId1), /* incognito= */ false));

        Intent startedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(startedIntent);
    }

    @Test
    public void testOpenBookmarksInNewTabGroupWithTitle() {
        stubBookmarks(mBookmarkItem1);
        String testTitle = "Custom Folder Title";
        assertTrue(
                mOpener.openBookmarksInNewTabGroup(
                        Collections.singletonList(mBookmarkId1),
                        /* incognito= */ false,
                        testTitle));

        Intent startedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(startedIntent);
        assertEquals(
                (Integer) TabLaunchType.FROM_BOOKMARK_BAR_BACKGROUND,
                IntentUtils.safeGetSerializableExtra(
                        startedIntent, BrowserIntentUtils.EXTRA_TAB_LAUNCH_TYPE));
        assertTrue(
                startedIntent.getBooleanExtra(
                        BrowserIntentUtils.EXTRA_OPEN_ADDITIONAL_URLS_IN_TAB_GROUP, false));
        assertEquals(
                testTitle, startedIntent.getStringExtra(BrowserIntentUtils.EXTRA_TAB_GROUP_TITLE));
    }

    @Test
    public void testOpenBookmarksInNewTabGroupWithoutTitle() {
        stubBookmarks(mBookmarkItem1);
        assertTrue(
                mOpener.openBookmarksInNewTabGroup(
                        Collections.singletonList(mBookmarkId1),
                        /* incognito= */ false,
                        /* title= */ null));

        Intent startedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(startedIntent);
        assertEquals(
                (Integer) TabLaunchType.FROM_BOOKMARK_BAR_BACKGROUND,
                IntentUtils.safeGetSerializableExtra(
                        startedIntent, BrowserIntentUtils.EXTRA_TAB_LAUNCH_TYPE));
        assertTrue(
                startedIntent.getBooleanExtra(
                        BrowserIntentUtils.EXTRA_OPEN_ADDITIONAL_URLS_IN_TAB_GROUP, false));
        assertTrue(!startedIntent.hasExtra(BrowserIntentUtils.EXTRA_TAB_GROUP_TITLE));
    }

    @Test
    public void testOpenBookmarksInNewTabs_WithTitleButNonGroupLaunchType() {
        stubBookmarks(mBookmarkItem1);
        String testTitle = "Custom Folder Title";
        Bundle extras = new Bundle();
        extras.putString(BrowserIntentUtils.EXTRA_TAB_GROUP_TITLE, testTitle);
        assertTrue(
                mOpener.openBookmarksInNewTabs(
                        Collections.singletonList(mBookmarkId1),
                        /* incognito= */ false,
                        TabLaunchType.FROM_LINK,
                        extras));

        Intent startedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(startedIntent);
        assertEquals(
                (Integer) TabLaunchType.FROM_LINK,
                IntentUtils.safeGetSerializableExtra(
                        startedIntent, BrowserIntentUtils.EXTRA_TAB_LAUNCH_TYPE));
        assertFalse(
                startedIntent.getBooleanExtra(
                        BrowserIntentUtils.EXTRA_OPEN_ADDITIONAL_URLS_IN_TAB_GROUP, false));
        assertEquals(
                testTitle, startedIntent.getStringExtra(BrowserIntentUtils.EXTRA_TAB_GROUP_TITLE));
    }

    @Test
    public void testOpenBookmarksInNewWindow() {
        stubBookmarks(mBookmarkItem1);
        assertTrue(
                mOpener.openBookmarksInNewWindow(
                        Collections.singletonList(mBookmarkId1), /* incognito= */ false));

        Intent startedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(startedIntent);
        assertTrue(startedIntent.getBooleanExtra(Browser.EXTRA_CREATE_NEW_TAB, false));
        assertFalse(
                startedIntent.getBooleanExtra(
                        BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_WINDOW, true));
        assertFalse(
                startedIntent.getBooleanExtra(
                        BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, true));

        assertTrue(
                mOpener.openBookmarksInNewWindow(
                        Collections.singletonList(mBookmarkId1), /* incognito= */ true));

        startedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(startedIntent);
        assertTrue(startedIntent.getBooleanExtra(Browser.EXTRA_CREATE_NEW_TAB, false));
        assertTrue(
                startedIntent.getBooleanExtra(
                        BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_WINDOW, false));
        assertTrue(
                startedIntent.getBooleanExtra(
                        BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, false));
    }

    @Test
    public void testOpenFolderBookmarksInNewTabs() {
        stubFolderWithChildren();
        assertTrue(
                mOpener.openFolderBookmarksInNewTabs(
                        mFolderId,
                        /* incognito= */ false,
                        TabLaunchType.FROM_BOOKMARK_BAR_BACKGROUND));

        Intent startedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(startedIntent);
        assertTrue(
                startedIntent.getBooleanExtra(
                        BrowserIntentUtils.EXTRA_DISABLE_INITIALIZE_RENDERER, false));

        // Folder has [A, B, C]. Forward launch -> [A, B, C].
        assertEquals(mBookmarkItem1.getUrl().getSpec(), startedIntent.getDataString());
        List<String> additionalUrls =
                startedIntent.getStringArrayListExtra(BrowserIntentUtils.EXTRA_ADDITIONAL_URLS);
        assertNotNull(additionalUrls);
        assertEquals(2, additionalUrls.size());
        assertEquals(mBookmarkItem2.getUrl().getSpec(), additionalUrls.get(0));
        assertEquals(mBookmarkItem3.getUrl().getSpec(), additionalUrls.get(1));
    }

    @Test
    public void testOpenBookmarksInNewTabs_MultipleBookmarksOrdering() {
        stubBookmarks(mBookmarkItem1, mBookmarkItem2, mBookmarkItem3);
        assertTrue(
                mOpener.openBookmarksInNewTabs(
                        Arrays.asList(mBookmarkId1, mBookmarkId2, mBookmarkId3),
                        /* incognito= */ false));

        Intent startedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(startedIntent);
        assertEquals(mBookmarkItem1.getUrl().getSpec(), startedIntent.getDataString());
        List<String> additionalUrls =
                startedIntent.getStringArrayListExtra(BrowserIntentUtils.EXTRA_ADDITIONAL_URLS);
        assertNotNull(additionalUrls);
        assertEquals(2, additionalUrls.size());
        assertEquals(mBookmarkItem2.getUrl().getSpec(), additionalUrls.get(0));
        assertEquals(mBookmarkItem3.getUrl().getSpec(), additionalUrls.get(1));
    }

    @Test
    public void testOpenFolderBookmarksInNewTabGroup_Ordering() {
        stubFolderWithChildren();
        assertTrue(
                mOpener.openFolderBookmarksInNewTabGroup(
                        mFolderId, /* incognito= */ false, "Test Group"));

        Intent startedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(startedIntent);
        assertEquals(mBookmarkItem1.getUrl().getSpec(), startedIntent.getDataString());
        List<String> additionalUrls =
                startedIntent.getStringArrayListExtra(BrowserIntentUtils.EXTRA_ADDITIONAL_URLS);
        assertNotNull(additionalUrls);
        assertEquals(2, additionalUrls.size());
        assertEquals(mBookmarkItem2.getUrl().getSpec(), additionalUrls.get(0));
        assertEquals(mBookmarkItem3.getUrl().getSpec(), additionalUrls.get(1));
        assertTrue(
                startedIntent.getBooleanExtra(
                        BrowserIntentUtils.EXTRA_OPEN_ADDITIONAL_URLS_IN_TAB_GROUP, false));
        assertEquals(
                "Test Group",
                startedIntent.getStringExtra(BrowserIntentUtils.EXTRA_TAB_GROUP_TITLE));
    }

    @Test
    public void testOpenBookmarksInNewWindow_MultipleBookmarksOrdering() {
        stubBookmarks(mBookmarkItem1, mBookmarkItem2, mBookmarkItem3);
        assertTrue(
                mOpener.openBookmarksInNewWindow(
                        Arrays.asList(mBookmarkId1, mBookmarkId2, mBookmarkId3),
                        /* incognito= */ false));

        Intent startedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(startedIntent);
        assertEquals(mBookmarkItem1.getUrl().getSpec(), startedIntent.getDataString());
        List<String> additionalUrls =
                startedIntent.getStringArrayListExtra(BrowserIntentUtils.EXTRA_ADDITIONAL_URLS);
        assertNotNull(additionalUrls);
        assertEquals(2, additionalUrls.size());
        assertEquals(mBookmarkItem2.getUrl().getSpec(), additionalUrls.get(0));
        assertEquals(mBookmarkItem3.getUrl().getSpec(), additionalUrls.get(1));
    }

    @Test
    public void testOpenFolderBookmarksInNewWindow() {
        stubFolderWithChildren();
        assertTrue(mOpener.openFolderBookmarksInNewWindow(mFolderId, /* incognito= */ false));

        Intent startedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(startedIntent);
        assertEquals(mBookmarkItem1.getUrl().getSpec(), startedIntent.getDataString());
        List<String> additionalUrls =
                startedIntent.getStringArrayListExtra(BrowserIntentUtils.EXTRA_ADDITIONAL_URLS);
        assertNotNull(additionalUrls);
        assertEquals(2, additionalUrls.size());
        assertEquals(mBookmarkItem2.getUrl().getSpec(), additionalUrls.get(0));
        assertEquals(mBookmarkItem3.getUrl().getSpec(), additionalUrls.get(1));
    }

    @Test
    public void testExtractBookmarkChildrenFromFolder() {
        stubFolderWithChildren();
        List<BookmarkId> children = mOpener.extractBookmarkChildrenFromFolder(mFolderId);
        // Original order: mBookmarkId1, mBookmarkId2, mNestedFolderId, mBookmarkId3
        // Non-folders: mBookmarkId1, mBookmarkId2, mBookmarkId3
        // Result should be in forward order
        assertEquals(3, children.size());
        assertEquals(mBookmarkId1, children.get(0));
        assertEquals(mBookmarkId2, children.get(1));
        assertEquals(mBookmarkId3, children.get(2));
    }

    @Test
    public void testOpenBookmarkInCurrentTab_JavascriptBookmarklet() {
        stubBookmarks(mJavascriptBookmarkItem);
        mCurrentTab = null;
        assertFalse(
                mOpener.openBookmarkInCurrentTab(mJavascriptBookmarkId, /* incognito= */ false));
        mCurrentTab = mTab;

        when(mTab.isNativePage()).thenReturn(true);
        assertFalse(
                mOpener.openBookmarkInCurrentTab(mJavascriptBookmarkId, /* incognito= */ false));
        when(mTab.isNativePage()).thenReturn(false);

        when(mTab.isDestroyed()).thenReturn(true);
        assertFalse(
                mOpener.openBookmarkInCurrentTab(mJavascriptBookmarkId, /* incognito= */ false));
        when(mTab.isDestroyed()).thenReturn(false);

        assertFalse(mOpener.openBookmarkInCurrentTab(mJavascriptBookmarkId, /* incognito= */ true));
        verify(mTab, never()).loadUrl(any());

        assertTrue(mOpener.openBookmarkInCurrentTab(mJavascriptBookmarkId, /* incognito= */ false));
        assertNull(shadowOf(mActivity).getNextStartedActivity());
        verify(mTab).loadUrl(mLoadUrlParamsCaptor.capture());
        assertEquals(
                mJavascriptBookmarkItem.getUrl().getSpec(),
                mLoadUrlParamsCaptor.getValue().getUrl());
        assertEquals(
                PageTransition.AUTO_BOOKMARK, mLoadUrlParamsCaptor.getValue().getTransitionType());
    }

    @Test
    public void testBatchOpenSkipsJavascriptBookmarks() {
        stubBookmarks(mJavascriptBookmarkItem, mBookmarkItem1, mBookmarkItem2);
        assertFalse(
                mOpener.openBookmarksInNewTabs(
                        Collections.singletonList(mJavascriptBookmarkId), /* incognito= */ false));
        assertNull(shadowOf(mActivity).getNextStartedActivity());

        // Skipping a leading bookmarklet promotes the first web URL to the primary Intent data URI.
        when(mBookmarkModel.getChildIds(mFolderId))
                .thenReturn(Arrays.asList(mJavascriptBookmarkId, mBookmarkId1, mBookmarkId2));
        assertTrue(
                mOpener.openFolderBookmarksInNewTabs(
                        mFolderId,
                        /* incognito= */ false,
                        TabLaunchType.FROM_BOOKMARK_BAR_BACKGROUND));

        Intent startedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(startedIntent);
        assertEquals(mBookmarkItem1.getUrl().getSpec(), startedIntent.getDataString());
        List<String> additionalUrls =
                startedIntent.getStringArrayListExtra(BrowserIntentUtils.EXTRA_ADDITIONAL_URLS);
        assertEquals(Collections.singletonList(mBookmarkItem2.getUrl().getSpec()), additionalUrls);
    }

    @Test
    public void testOpenBookmark_offTheRecordProfile_usesOriginalProfile() {
        BookmarkModel.setInstanceForTesting(null);
        BookmarkBridgeJni.setInstanceForTesting(mBookmarkBridgeNatives);
        when(mOtrProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mBookmarkBridgeNatives.nativeGetForProfile(mProfile)).thenReturn(mBookmarkModel);
        when(mBookmarkModel.getBookmarkById(mBookmarkId1)).thenReturn(mBookmarkItem1);

        BookmarkOpenerImpl opener =
                new BookmarkOpenerImpl(
                        () -> mOtrProfile,
                        mActivity,
                        new ComponentName(mActivity, "TestActivity"),
                        mMultiInstanceManager,
                        () -> mCurrentTab);

        assertTrue(opener.openBookmarkInCurrentTab(mBookmarkId1, /* incognito= */ true));
        verify(mBookmarkBridgeNatives).nativeGetForProfile(mProfile);
        verify(mBookmarkBridgeNatives, never()).nativeGetForProfile(mOtrProfile);
        assertNotNull(shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    public void testOpenBookmarkInCurrentTab_nullComponentName_targetsLauncherAlias() {
        stubBookmarks(mBookmarkItem1);
        BookmarkOpenerImpl opener =
                new BookmarkOpenerImpl(
                        () -> mProfile,
                        mActivity,
                        /* componentName= */ null,
                        mMultiInstanceManager,
                        () -> mCurrentTab);

        assertTrue(opener.openBookmarkInCurrentTab(mBookmarkId1, /* incognito= */ false));

        Intent startedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(startedIntent);
        assertNotNull(startedIntent.getComponent());
        assertEquals(
                BrowserIntentUtils.CHROME_LAUNCHER_ACTIVITY_CLASS_NAME,
                startedIntent.getComponent().getClassName());
    }

    @Test
    public void testOpenBookmarkInCurrentTab_delegatesToMultiWindowIntentDelegate() {
        stubBookmarks(mBookmarkItem1);
        ServiceLoaderUtil.setInstanceForTesting(
                MultiWindowIntentDelegate.class, mMultiWindowIntentDelegate);
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(2);
        when(mMultiWindowIntentDelegate.launchIntentInInstance(any(), eq(2))).thenReturn(true);

        assertTrue(mOpener.openBookmarkInCurrentTab(mBookmarkId1, /* incognito= */ false));

        ArgumentCaptor<Intent> intentCaptor = ArgumentCaptor.forClass(Intent.class);
        verify(mMultiWindowIntentDelegate).launchIntentInInstance(intentCaptor.capture(), eq(2));
        assertEquals(
                2,
                intentCaptor
                        .getValue()
                        .getIntExtra(
                                BrowserIntentUtils.EXTRA_WINDOW_ID,
                                MultiInstanceManager.INVALID_WINDOW_ID));
        assertNull(shadowOf(mActivity).getNextStartedActivity());

        when(mMultiWindowIntentDelegate.launchIntentInInstance(any(), eq(2))).thenReturn(false);
        assertTrue(mOpener.openBookmarkInCurrentTab(mBookmarkId1, /* incognito= */ false));
        assertNotNull(shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    public void testOpenBookmarksInNewWindow_delegatesPrepareNewWindowIntent() {
        stubBookmarks(mBookmarkItem1);
        ServiceLoaderUtil.setInstanceForTesting(
                MultiWindowIntentDelegate.class, mMultiWindowIntentDelegate);

        assertTrue(
                mOpener.openBookmarksInNewWindow(
                        Collections.singletonList(mBookmarkId1), /* incognito= */ false));

        ArgumentCaptor<Intent> intentCaptor = ArgumentCaptor.forClass(Intent.class);
        verify(mMultiWindowIntentDelegate)
                .prepareNewWindowIntent(intentCaptor.capture(), eq(mActivity));
        Intent startedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(startedIntent);
        assertTrue(intentCaptor.getValue().filterEquals(startedIntent));
    }

    @Test
    public void testIsOpenInNewWindowSupported_delegatesToMultiWindowIntentDelegate() {
        ServiceLoaderUtil.setInstanceForTesting(
                MultiWindowIntentDelegate.class, mMultiWindowIntentDelegate);

        when(mMultiWindowIntentDelegate.isOpenInNewWindowSupported(mActivity)).thenReturn(true);
        assertTrue(mOpener.isOpenInNewWindowSupported());

        when(mMultiWindowIntentDelegate.isOpenInNewWindowSupported(mActivity)).thenReturn(false);
        assertFalse(mOpener.isOpenInNewWindowSupported());
    }
}
