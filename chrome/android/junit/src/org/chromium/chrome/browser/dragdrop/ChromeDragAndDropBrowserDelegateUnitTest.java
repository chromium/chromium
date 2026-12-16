// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.dragdrop;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import static org.chromium.ui.dragdrop.DropDataProviderImpl.CLEAR_CACHE_PARAM;
import static org.chromium.ui.dragdrop.DropDataProviderImpl.SET_INTERVAL_METHOD_NAME;

import android.app.Activity;
import android.content.ClipData;
import android.content.ClipData.Item;
import android.content.ClipDescription;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager.NameNotFoundException;
import android.content.pm.ProviderInfo;
import android.net.Uri;
import android.os.Bundle;
import android.os.Process;
import android.view.DragAndDropPermissions;
import android.view.DragEvent;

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
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowContentResolver;

import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.multiwindow.MultiWindowTestUtils;
import org.chromium.chrome.browser.price_tracking.PriceTrackingFeatures;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadata;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.content_public.common.ContentFeatures;
import org.chromium.ui.base.MimeTypeUtils;
import org.chromium.ui.base.UiAndroidFeatures;
import org.chromium.ui.dragdrop.DragDropMetricUtils.UrlIntentSource;
import org.chromium.ui.dragdrop.DropDataContentProvider;
import org.chromium.ui.dragdrop.DropDataProviderImpl;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.Map.Entry;

/** Unit test for {@link ChromeDragAndDropBrowserDelegate}. */
@RunWith(BaseRobolectricTestRunner.class)
@Features.EnableFeatures(ContentFeatures.TOUCH_DRAG_AND_CONTEXT_MENU)
@Features.DisableFeatures(ChromeFeatureList.ANIMATED_IMAGE_DRAG_SHADOW)
public class ChromeDragAndDropBrowserDelegateUnitTest {
    private static final int CUSTOM_INTERVAL_MS = 10_000;
    private static final TabGroupId TAB_GROUP_ID = TabGroupId.generateNew();

    /** An Activity that returns canned {@link DragAndDropPermissions}. */
    private static class TestDragAndDropActivity extends Activity {
        private DragAndDropPermissions mDragAndDropPermissions;

        @Override
        public DragAndDropPermissions requestDragAndDropPermissions(DragEvent event) {
            return mDragAndDropPermissions;
        }
    }

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private DragEvent mDragEvent;
    @Mock private DragAndDropPermissions mDragAndDropPermissions;
    @Mock private Profile mProfile;
    @Mock private DropDataProviderImpl mDropDataProviderImpl;
    @Captor private ArgumentCaptor<Bundle> mBundleCaptor;

    private TestDragAndDropActivity mActivity;
    private Context mApplicationContext;
    private ChromeDragAndDropBrowserDelegate mDelegate;

    @Before
    public void setup() throws NameNotFoundException {
        mApplicationContext = ContextUtils.getApplicationContext();
        ContextUtils.initApplicationContextForTests(mApplicationContext);
        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(false);

        mActivity = Robolectric.buildActivity(TestDragAndDropActivity.class).get();
        mActivity.mDragAndDropPermissions = mDragAndDropPermissions;

        mDelegate = new ChromeDragAndDropBrowserDelegate(() -> mActivity);
    }

    @After
    public void teardown() {
        ChromeDragAndDropBrowserDelegate.setClipDataItemWithPendingIntentForTesting(null);
    }

    @Test
    @Features.EnableFeatures(
            ContentFeatures.TOUCH_DRAG_AND_CONTEXT_MENU
                    + ":"
                    + ChromeDragAndDropBrowserDelegate.PARAM_DROP_IN_CHROME
                    + "/true")
    public void testDragAndDropBrowserDelegate_getDragAndDropPermissions() {
        mDelegate = new ChromeDragAndDropBrowserDelegate(() -> mActivity);
        assertTrue("SupportDropInChrome should be true.", mDelegate.getSupportDropInChrome());
        assertFalse(
                "SupportAnimatedImageDragShadow should be false.",
                mDelegate.getSupportAnimatedImageDragShadow());

        DragAndDropPermissions permissions = mDelegate.getDragAndDropPermissions(mDragEvent);
        assertNotNull("DragAndDropPermissions should not be null.", permissions);
    }

    @Test
    @Features.EnableFeatures(
            ContentFeatures.TOUCH_DRAG_AND_CONTEXT_MENU
                    + ":"
                    + ChromeDragAndDropBrowserDelegate.PARAM_DROP_IN_CHROME
                    + "/false")
    public void testDragAndDropBrowserDelegate_NotSupportDropInChrome() {
        mDelegate = new ChromeDragAndDropBrowserDelegate(() -> mActivity);
        assertFalse("SupportDropInChrome should be false.", mDelegate.getSupportDropInChrome());

        AssertionError error = null;
        try {
            mDelegate.getDragAndDropPermissions(mDragEvent);
        } catch (AssertionError e) {
            error = e;
        }

        assertNotNull(
                "getDragAndDropPermissions should raise assert exception "
                        + "when accessed with drop in Chrome disabled.",
                error);
    }

    @Test
    @Config(sdk = 30)
    public void testDragAndDropBrowserDelegate_createLinkIntent_PostR() {
        MultiWindowTestUtils.enableMultiInstance();
        Intent intent =
                mDelegate.createUrlIntent(
                        JUnitTestGURLs.EXAMPLE_URL.getSpec(), UrlIntentSource.TAB_IN_STRIP);
        assertEquals(
                "The intent flags should match.",
                Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_MULTIPLE_TASK,
                intent.getFlags());
        assertEquals(
                "The intent class should be DragAndDropLauncherActivity.",
                DragAndDropLauncherActivity.class.getName(),
                intent.getComponent().getClassName());
        assertTrue(
                "The intent should contain the CATEGORY_BROWSABLE category.",
                intent.getCategories().contains(Intent.CATEGORY_BROWSABLE));
        assertTrue(
                "preferNew extra should be true.",
                intent.getBooleanExtra(BrowserIntentUtils.EXTRA_PREFER_NEW, false));
        assertEquals(
                "The intent should contain Uri data.",
                Uri.parse(JUnitTestGURLs.EXAMPLE_URL.getSpec()),
                intent.getData());
        assertFalse(
                "The intent should not contain the trusted application extra.",
                intent.hasExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA));
        assertEquals(
                "The UrlIntentSource extra should match.",
                UrlIntentSource.TAB_IN_STRIP,
                intent.getIntExtra(IntentHandler.EXTRA_URL_DRAG_SOURCE, UrlIntentSource.UNKNOWN));
    }

    @Test
    @Config(sdk = BaseRobolectricTestRunner.MIN_SDK)
    public void testDragAndDropBrowserDelegate_createLinkIntent_PreR() {
        Intent intent =
                mDelegate.createUrlIntent(
                        JUnitTestGURLs.EXAMPLE_URL.getSpec(), UrlIntentSource.LINK);
        assertNull("The intent should be null on R- versions.", intent);
    }

    @Test
    public void testBuildTabClipData() {
        testBuildClipData(/* isGroupDrag= */ false);
    }

    @Test
    public void testBuildTabGroupClipData() {
        testBuildClipData(/* isGroupDrag= */ true);
    }

    @Test
    public void testBuildClipDataForTabDragWithItemFromBuilder() {
        testBuildClipDataForTabOrGroupDragToCreateNewInstance(
                /* withItem= */ true, /* isGroupDrag= */ false);
    }

    @Test
    public void testBuildClipDataForTabDragWithNullItemFromBuilder() {
        testBuildClipDataForTabOrGroupDragToCreateNewInstance(
                /* withItem= */ false, /* isGroupDrag= */ false);
    }

    @Test
    public void testBuildClipDataForTabGroupDragWithItemFromBuilder() {
        testBuildClipDataForTabOrGroupDragToCreateNewInstance(
                /* withItem= */ true, /* isGroupDrag= */ true);
    }

    @Test
    public void testBuildClipDataForTabGroupDragWithNullItemFromBuilder() {
        testBuildClipDataForTabOrGroupDragToCreateNewInstance(
                /* withItem= */ false, /* isGroupDrag= */ true);
    }

    @Test
    public void testBuildFlags_dropDataHasNoBrowserContent() {
        assertThrows(
                AssertionError.class,
                () ->
                        testBuildFlagsDropDataHasBrowserContent(
                                /* isGroupDrag= */ false,
                                /* allowDragToCreateNewInstance= */ true,
                                /* hasBrowserContent= */ false));
    }

    @Test
    public void testBuildFlags_dropDataHasTabAndTabDragToCreateInstanceNotAllowed() {
        testBuildFlagsDropDataHasBrowserContent(
                /* isGroupDrag= */ false,
                /* allowDragToCreateNewInstance= */ false,
                /* hasBrowserContent= */ true);
    }

    @Test
    public void testBuildFlags_dropDataHasTabAndTabDragToCreateInstanceAllowed() {
        testBuildFlagsDropDataHasBrowserContent(
                /* isGroupDrag= */ false,
                /* allowDragToCreateNewInstance= */ true,
                /* hasBrowserContent= */ true);
    }

    @Test
    public void testBuildFlags_dropDataHasTabGroupMetadataAndDragToCreateInstanceNotAllowed() {
        testBuildFlagsDropDataHasBrowserContent(
                /* isGroupDrag= */ true,
                /* allowDragToCreateNewInstance= */ false,
                /* hasBrowserContent= */ true);
    }

    @Test
    public void testBuildFlags_dropDataHasTabGroupMetadataAndDragToCreateInstanceAllowed() {
        testBuildFlagsDropDataHasBrowserContent(
                /* isGroupDrag= */ false,
                /* allowDragToCreateNewInstance= */ true,
                /* hasBrowserContent= */ true);
    }

    @Test
    @DisableFeatures(UiAndroidFeatures.CLANK_STARTUP_OPTIMIZATIONS_UI_ANDROID)
    @EnableFeatures(
            ContentFeatures.TOUCH_DRAG_AND_CONTEXT_MENU
                    + ":ClearCacheDelayedMs/"
                    + CUSTOM_INTERVAL_MS)
    public void testClearCachedDataInterval_flagDisabledAlwaysUpdates() {
        setUpDropDataProvider();

        new ChromeDragAndDropBrowserDelegate(() -> mActivity);
        new ChromeDragAndDropBrowserDelegate(() -> mActivity);

        verify(mDropDataProviderImpl, times(2))
                .call(eq(SET_INTERVAL_METHOD_NAME), eq(""), mBundleCaptor.capture());
        assertEquals(
                CUSTOM_INTERVAL_MS, mBundleCaptor.getAllValues().get(0).getInt(CLEAR_CACHE_PARAM));
        assertEquals(
                CUSTOM_INTERVAL_MS, mBundleCaptor.getAllValues().get(1).getInt(CLEAR_CACHE_PARAM));
    }

    @Test
    @EnableFeatures({
        UiAndroidFeatures.CLANK_STARTUP_OPTIMIZATIONS_UI_ANDROID,
        ContentFeatures.TOUCH_DRAG_AND_CONTEXT_MENU + ":ClearCacheDelayedMs/" + CUSTOM_INTERVAL_MS,
    })
    public void testClearCachedDataInterval_flagEnabledDeduplicatesAfterSuccess() {
        setUpDropDataProvider();
        ChromeDragAndDropBrowserDelegate.resetClearCachedDataIntervalForTesting();
        when(mDropDataProviderImpl.call(eq(SET_INTERVAL_METHOD_NAME), eq(""), any()))
                .thenThrow(new SecurityException("Simulated failure"))
                .thenReturn(null);

        new ChromeDragAndDropBrowserDelegate(() -> mActivity);
        new ChromeDragAndDropBrowserDelegate(() -> mActivity);
        new ChromeDragAndDropBrowserDelegate(() -> mActivity);

        verify(mDropDataProviderImpl, times(2))
                .call(eq(SET_INTERVAL_METHOD_NAME), eq(""), mBundleCaptor.capture());
        assertEquals(
                CUSTOM_INTERVAL_MS, mBundleCaptor.getAllValues().get(0).getInt(CLEAR_CACHE_PARAM));
        assertEquals(
                CUSTOM_INTERVAL_MS, mBundleCaptor.getAllValues().get(1).getInt(CLEAR_CACHE_PARAM));
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.CLANK_STARTUP_OPTIMIZATIONS_UI_ANDROID)
    public void testClearCachedDataInterval_flagEnabledSkipsDefaultInterval() {
        setUpDropDataProvider();
        ChromeDragAndDropBrowserDelegate.resetClearCachedDataIntervalForTesting();

        new ChromeDragAndDropBrowserDelegate(() -> mActivity);
        new ChromeDragAndDropBrowserDelegate(() -> mActivity);

        verifyNoInteractions(mDropDataProviderImpl);
    }

    private void testBuildClipData(boolean isGroupDrag) {
        MultiWindowTestUtils.enableMultiInstance();
        var dropData = isGroupDrag ? createTabGroupDropData(false) : createTabDropData(1, false);
        var data = mDelegate.buildClipData(dropData);
        assertEquals(
                "The browser clip data is not as expected",
                dropData.buildTabClipDataText(mApplicationContext),
                data.getItemAt(0).getText());
        assertNull("The clip data should not have intent set.", data.getItemAt(0).getIntent());
        if (isGroupDrag) {
            assertTrue(
                    "The clip data should contain chrome/tab_group mimetype.",
                    data.getDescription().hasMimeType(MimeTypeUtils.CHROME_MIMETYPE_TAB_GROUP));
        } else {
            assertTrue(
                    "The clip data should contain chrome/tab mimetype.",
                    data.getDescription().hasMimeType(MimeTypeUtils.CHROME_MIMETYPE_TAB));
        }
        assertTrue(
                "The clip data should contain text/plain mimetype.",
                data.getDescription().hasMimeType(ClipDescription.MIMETYPE_TEXT_PLAIN));
        assertTrue(
                "The clip data should contain text/vnd.android.intent mimetype.",
                data.getDescription().hasMimeType(ClipDescription.MIMETYPE_TEXT_INTENT));
    }

    private void testBuildClipDataForTabOrGroupDragToCreateNewInstance(
            boolean withItem, boolean isGroupDrag) {
        MultiWindowTestUtils.enableMultiInstance();
        var dropData = isGroupDrag ? createTabGroupDropData(true) : createTabDropData(1, true);
        var data = buildClipData(dropData, withItem);
        assertNotNull("The clip data should have an intent set.", data.getItemAt(0).getIntent());
        if (isGroupDrag) {
            assertEquals(
                    "Tab group metadata extra is incorrect.",
                    IntentHandler.getTabGroupMetadata(data.getItemAt(0).getIntent()),
                    buildTabGroupMetadata());
        } else {
            var tab = MockTab.createAndInitialize(1, mProfile);
            assertEquals(
                    "Tab id extra is incorrect.",
                    tab.getId(),
                    data.getItemAt(0)
                            .getIntent()
                            .getIntExtra(IntentHandler.EXTRA_DRAGGED_TAB_ID, Tab.INVALID_TAB_ID));
        }
    }

    private void testBuildFlagsDropDataHasBrowserContent(
            boolean isGroupDrag, boolean allowDragToCreateNewInstance, boolean hasBrowserContent) {
        MultiWindowTestUtils.enableMultiInstance();
        int originalFlag = 0;
        var dropData =
                hasBrowserContent
                        ? (isGroupDrag
                                ? createTabGroupDropData(allowDragToCreateNewInstance)
                                : createTabDropData(1, allowDragToCreateNewInstance))
                        : new ChromeTabDropDataAndroid.Builder().build();
        var flags = mDelegate.buildFlags(originalFlag, dropData);
        if (!hasBrowserContent) {
            assertEquals("Original flag should not be modified.", originalFlag, flags);
        } else if (allowDragToCreateNewInstance) {
            assertTrue(
                    "Drag flags should contain DRAG_FLAG_GLOBAL_SAME_APPLICATION.",
                    (flags & (1 << 12)) != 0);
            assertTrue(
                    "Drag flags should contain DRAG_FLAG_START_INTENT_SENDER_ON_UNHANDLED_DRAG.",
                    (flags & (1 << 13)) != 0);
        } else {
            assertEquals("Original flag should not be modified.", originalFlag, flags);
        }
    }

    private ChromeDropDataAndroid createTabGroupDropData(boolean allowDragToCreateNewInstance) {
        return new ChromeTabGroupDropDataAndroid.Builder()
                .withTabGroupMetadata(buildTabGroupMetadata())
                .withTabs(new ArrayList<Tab>()) // Unimportant for this test; must be non-null.
                .withAllowDragToCreateInstance(allowDragToCreateNewInstance)
                .build();
    }

    private ChromeDropDataAndroid createTabDropData(
            int tabId, boolean allowDragToCreateNewInstance) {
        Tab tab = MockTab.createAndInitialize(tabId, mProfile);
        return new ChromeTabDropDataAndroid.Builder()
                .withTab(tab)
                .withAllowDragToCreateInstance(allowDragToCreateNewInstance)
                .build();
    }

    private ClipData buildClipData(ChromeDropDataAndroid dropData, boolean withItem) {
        int sourceWindowId = TabWindowManagerSingleton.getInstance().getIdForWindow(mActivity);
        var item =
                withItem
                        ? new Item(
                                DragAndDropLauncherActivity.buildTabOrGroupIntent(
                                        dropData,
                                        mActivity,
                                        sourceWindowId,
                                        /* destWindowId= */ TabWindowManager.INVALID_WINDOW_ID))
                        : null;
        ChromeDragAndDropBrowserDelegate.setClipDataItemWithPendingIntentForTesting(item);
        return mDelegate.buildClipData(dropData);
    }

    private TabGroupMetadata buildTabGroupMetadata() {
        String tabGroupTitle = "Regrouped tabs";
        ArrayList<Entry<Integer, String>> tabIdsToUrls =
                new ArrayList<>(
                        List.of(
                                Map.entry(1, "https://www.amazon.com/"),
                                Map.entry(2, "https://www.youtube.com/"),
                                Map.entry(3, "https://www.facebook.com/")));

        return new TabGroupMetadata(
                /* selectedTabId= */ 1,
                /* sourceWindowId= */ TabWindowManager.INVALID_WINDOW_ID,
                TAB_GROUP_ID,
                tabIdsToUrls,
                /* tabGroupColor= */ 0,
                tabGroupTitle,
                /* mhtmlTabTitle= */ null,
                /* tabGroupCollapsed= */ false,
                /* isIncognito= */ false);
    }

    private void setUpDropDataProvider() {
        String authority = DropDataProviderImpl.FULL_AUTH_URI.getAuthority();
        DropDataContentProvider provider = new DropDataContentProvider();
        ProviderInfo providerInfo = new ProviderInfo();
        providerInfo.authority = authority;
        provider.attachInfo(mApplicationContext, providerInfo);
        provider.setDropDataProviderImpl(mDropDataProviderImpl);
        ShadowContentResolver.registerProviderInternal(authority, provider);

        PackageInfo packageInfo = new PackageInfo();
        packageInfo.packageName = mApplicationContext.getPackageName();
        packageInfo.applicationInfo = new ApplicationInfo();
        packageInfo.applicationInfo.packageName = packageInfo.packageName;
        packageInfo.applicationInfo.uid = Process.myUid();
        ProviderInfo ownedProviderInfo = new ProviderInfo();
        ownedProviderInfo.authority = authority;
        ownedProviderInfo.name = DropDataContentProvider.class.getName();
        ownedProviderInfo.packageName = packageInfo.packageName;
        ownedProviderInfo.applicationInfo = packageInfo.applicationInfo;
        packageInfo.providers = new ProviderInfo[] {ownedProviderInfo};
        Shadows.shadowOf(mApplicationContext.getPackageManager()).installPackage(packageInfo);
    }
}
