// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.graphics.Bitmap;
import android.view.ContextThemeWrapper;

import androidx.test.core.app.ApplicationProvider;

import org.jni_zero.JniUniquePtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.compositor.LayerTitleCache.NativeLayerTitleCache;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabFavicon;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper.FaviconImageCallback;
import org.chromium.chrome.browser.ui.favicon.FaviconHelperJni;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tab_groups.TabGroupsFeatureMap;
import org.chromium.ui.resources.ResourceManager;
import org.chromium.ui.resources.dynamics.DynamicResourceLoader;
import org.chromium.url.GURL;

/** Tests for {@link LayerTitleCache}. */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures({TabGroupsFeatureMap.UPDATE_TAB_GROUP_COLORS})
public class LayerTitleCacheUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    private static final int TAB_STRIP_HEIGHT_PX = 40;
    private static final int TAB_ID = 7;

    @Mock private LayerTitleCache.Natives mLayerTitleCacheJni;
    @Mock private FaviconHelper.Natives mFaviconHelperJni;
    @Mock private ResourceManager mResourceManager;
    @Mock private DynamicResourceLoader mDynamicResourceLoader;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModel mIncognitoModel;
    @Mock private Tab mTab;
    @Mock private TabFavicon mTabFavicon;
    @Mock private Profile mProfile;

    private Context mContext;
    private JniUniquePtr<NativeLayerTitleCache> mNativePtr;
    private LayerTitleCache mLayerTitleCache;

    @Before
    public void setUp() {
        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        mNativePtr = JniUniquePtr.createForTesting(1L);
        LayerTitleCacheJni.setInstanceForTesting(mLayerTitleCacheJni);
        when(mLayerTitleCacheJni.init(
                        anyInt(), anyInt(), anyInt(), anyInt(), anyInt(), anyInt(), anyInt(),
                        anyInt(), anyInt(), anyInt(), any()))
                .thenReturn(mNativePtr);

        FaviconHelperJni.setInstanceForTesting(mFaviconHelperJni);
        LayerTitleCache.setIsRtlForTesting(false);
        TabFavicon.setInstanceForTesting(mTabFavicon);

        when(mResourceManager.getBitmapDynamicResourceLoader()).thenReturn(mDynamicResourceLoader);

        mLayerTitleCache =
                new LayerTitleCache(
                        mContext, mResourceManager, TAB_STRIP_HEIGHT_PX, mTabModelSelector);
    }

    @After
    public void tearDown() {
        mLayerTitleCache.shutDown();
    }

    private void setUpTab() {
        when(mTab.getId()).thenReturn(TAB_ID);
        when(mTab.getTitle()).thenReturn("Tab Title");
        when(mTab.getUrl()).thenReturn(new GURL("https://example.com"));
    }

    private void setUpHistoryFaviconFetch() {
        when(mFaviconHelperJni.init()).thenReturn(1L);
        when(mTab.getProfile()).thenReturn(mProfile);
    }

    @Test
    public void testGetUpdatedGroupTitle_NonCurrentModelAndNullBitmapNotCached() {
        when(mTabModelSelector.getModel(true)).thenReturn(mIncognitoModel);
        TabGroupId tabGroupId = TabGroupId.generateNew();
        // Group does not exist yet: null render must not register or poison cache.
        when(mIncognitoModel.containsTabGroup(tabGroupId)).thenReturn(false);
        mLayerTitleCache.getUpdatedGroupTitle(tabGroupId, "Group", /* incognito= */ true);
        verify(mDynamicResourceLoader, never()).registerResource(anyInt(), any());
        verify(mLayerTitleCacheJni, never())
                .updateGroupLayer(
                        any(), any(), anyInt(), anyInt(), anyInt(), anyBoolean(), anyBoolean());

        // Group exists only in the non-current incognito model while normal model is current.
        when(mIncognitoModel.containsTabGroup(tabGroupId)).thenReturn(true);
        when(mIncognitoModel.getTabGroupColor(tabGroupId)).thenReturn(TabGroupColorId.GREY);
        mLayerTitleCache.getUpdatedGroupTitle(tabGroupId, "Group", /* incognito= */ true);
        verify(mDynamicResourceLoader, times(1)).registerResource(anyInt(), any());
        verify(mLayerTitleCacheJni)
                .updateGroupLayer(
                        eq(mNativePtr),
                        eq(tabGroupId),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        eq(true),
                        eq(false));
        verify(mTabModelSelector, never()).getCurrentModel();
        verify(mTabModelSelector, never()).getModel(false);
    }

    @Test
    public void testGetUpdatedTitleOnly_DoesNotDirtyFavicon() {
        setUpTab();
        Bitmap liveFavicon = Bitmap.createBitmap(16, 16, Bitmap.Config.ARGB_8888);
        when(mTabFavicon.getFavicon(false)).thenReturn(liveFavicon);

        mLayerTitleCache.getUpdatedTitle(mTab, "");
        verify(mLayerTitleCacheJni, times(1))
                .updateLayer(
                        eq(mNativePtr),
                        eq(TAB_ID),
                        anyInt(),
                        anyInt(),
                        eq(false),
                        eq(false),
                        eq(false));

        when(mTab.getTitle()).thenReturn("Updated Title");
        mLayerTitleCache.getUpdatedTitleOnly(mTab, "");
        verify(mLayerTitleCacheJni)
                .updateTitle(eq(mNativePtr), eq(TAB_ID), anyInt(), eq(false), eq(false));
        verify(mLayerTitleCacheJni, times(1))
                .updateLayer(
                        eq(mNativePtr),
                        eq(TAB_ID),
                        anyInt(),
                        anyInt(),
                        anyBoolean(),
                        anyBoolean(),
                        anyBoolean());
        verify(mLayerTitleCacheJni, never()).updateIcon(any(), anyInt(), anyInt());
    }

    @Test
    public void testGetUpdatedTitleOnly_RefreshesOnDefaultFaviconUrlChange() {
        setUpTab();
        setUpHistoryFaviconFetch();
        when(mTabFavicon.getFavicon(false)).thenReturn(null);

        mLayerTitleCache.getUpdatedTitle(mTab, "");
        // Same URL still uses the same default favicon: title-only update suffices.
        when(mTab.getTitle()).thenReturn("Updated Title");
        mLayerTitleCache.getUpdatedTitleOnly(mTab, "");
        verify(mLayerTitleCacheJni, times(1))
                .updateTitle(eq(mNativePtr), eq(TAB_ID), anyInt(), eq(false), eq(false));
        verify(mLayerTitleCacheJni, times(1))
                .updateLayer(
                        eq(mNativePtr),
                        eq(TAB_ID),
                        anyInt(),
                        anyInt(),
                        anyBoolean(),
                        anyBoolean(),
                        anyBoolean());

        // URL change to an internal page alters the default favicon: falls back to full update.
        when(mTab.getUrl()).thenReturn(new GURL("chrome://newtab"));
        mLayerTitleCache.getUpdatedTitleOnly(mTab, "");
        verify(mLayerTitleCacheJni, times(2))
                .updateLayer(
                        eq(mNativePtr),
                        eq(TAB_ID),
                        anyInt(),
                        anyInt(),
                        eq(false),
                        eq(false),
                        eq(false));
    }

    @Test
    public void testUpdateFavicon_UsesUpdateIconWithoutRebitmappingTitle() {
        setUpTab();
        Bitmap initialFavicon = Bitmap.createBitmap(16, 16, Bitmap.Config.ARGB_8888);
        when(mTabFavicon.getFavicon(false)).thenReturn(initialFavicon);
        mLayerTitleCache.getUpdatedTitle(mTab, "");

        Bitmap updatedFavicon = Bitmap.createBitmap(16, 16, Bitmap.Config.ARGB_8888);
        when(mTabFavicon.getFavicon(false)).thenReturn(updatedFavicon);
        mLayerTitleCache.updateFavicon(mTab, "");

        verify(mLayerTitleCacheJni).updateIcon(eq(mNativePtr), eq(TAB_ID), anyInt());
        verify(mLayerTitleCacheJni, times(1))
                .updateLayer(
                        eq(mNativePtr),
                        eq(TAB_ID),
                        anyInt(),
                        anyInt(),
                        anyBoolean(),
                        anyBoolean(),
                        anyBoolean());
    }

    @Test
    public void testGetUpdatedTitleOnly_DoesNotClobberHistoryFetchedFavicon() {
        setUpTab();
        setUpHistoryFaviconFetch();
        when(mTab.isInitialized()).thenReturn(true);
        when(mTabFavicon.getFavicon(false)).thenReturn(null);
        ArgumentCaptor<FaviconImageCallback> callbackCaptor =
                ArgumentCaptor.forClass(FaviconImageCallback.class);

        mLayerTitleCache.getUpdatedTitle(mTab, "");
        verify(mFaviconHelperJni)
                .getLocalFaviconImageForURL(
                        eq(1L),
                        eq(mProfile),
                        eq(new GURL("https://example.com")),
                        anyInt(),
                        eq(false),
                        callbackCaptor.capture());

        Bitmap historyFavicon = Bitmap.createBitmap(16, 16, Bitmap.Config.ARGB_8888);
        callbackCaptor
                .getValue()
                .onFaviconAvailable(historyFavicon, new GURL("https://example.com/icon.png"));
        verify(mLayerTitleCacheJni, times(1)).updateIcon(eq(mNativePtr), eq(TAB_ID), anyInt());

        // Subsequent title-only update on the same URL must not fall back to default favicon.
        when(mTab.getTitle()).thenReturn("Updated Title");
        mLayerTitleCache.getUpdatedTitleOnly(mTab, "");
        verify(mLayerTitleCacheJni, times(1))
                .updateTitle(eq(mNativePtr), eq(TAB_ID), anyInt(), eq(false), eq(false));
        verify(mLayerTitleCacheJni, times(1))
                .updateLayer(
                        eq(mNativePtr),
                        eq(TAB_ID),
                        anyInt(),
                        anyInt(),
                        anyBoolean(),
                        anyBoolean(),
                        anyBoolean());
        verify(mLayerTitleCacheJni, times(1)).updateIcon(eq(mNativePtr), eq(TAB_ID), anyInt());
    }

    @Test
    public void testGetUpdatedTitleOnly_RefreshesOnNonDefaultFaviconUrlChange() {
        setUpTab();
        setUpHistoryFaviconFetch();
        when(mTab.isInitialized()).thenReturn(true);
        Bitmap liveFavicon = Bitmap.createBitmap(16, 16, Bitmap.Config.ARGB_8888);
        when(mTabFavicon.getFavicon(false)).thenReturn(liveFavicon);
        mLayerTitleCache.getUpdatedTitle(mTab, "");

        // Navigate to a new URL with no live favicon (e.g. error page or 404 favicon): must fall
        // back to full updateLayer() and trigger a history fetch for the new URL.
        GURL newUrl = new GURL("https://other.example");
        when(mTab.getUrl()).thenReturn(newUrl);
        when(mTabFavicon.getFavicon(false)).thenReturn(null);
        ArgumentCaptor<FaviconImageCallback> callbackCaptor =
                ArgumentCaptor.forClass(FaviconImageCallback.class);

        mLayerTitleCache.getUpdatedTitleOnly(mTab, "");
        verify(mLayerTitleCacheJni, times(2))
                .updateLayer(
                        eq(mNativePtr),
                        eq(TAB_ID),
                        anyInt(),
                        anyInt(),
                        eq(false),
                        eq(false),
                        eq(false));
        verify(mFaviconHelperJni)
                .getLocalFaviconImageForURL(
                        eq(1L),
                        eq(mProfile),
                        eq(newUrl),
                        anyInt(),
                        eq(false),
                        callbackCaptor.capture());

        // Null history result must not invoke updateIcon().
        callbackCaptor.getValue().onFaviconAvailable(null, newUrl);
        verify(mLayerTitleCacheJni, never()).updateIcon(any(), anyInt(), anyInt());
    }

    @Test
    public void testEnsureTitleBuilt_BuildsOnlyWhenUncached() {
        mLayerTitleCache.ensureTitleBuilt(Tab.INVALID_TAB_ID);
        verify(mTabModelSelector, never()).getTabById(anyInt());

        setUpTab();
        Bitmap liveFavicon = Bitmap.createBitmap(16, 16, Bitmap.Config.ARGB_8888);
        when(mTabFavicon.getFavicon(/* allowFallback= */ false)).thenReturn(liveFavicon);
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(mTab);

        mLayerTitleCache.ensureTitleBuilt(TAB_ID);
        mLayerTitleCache.ensureTitleBuilt(TAB_ID);
        verify(mTabModelSelector, times(1)).getTabById(TAB_ID);
        verify(mLayerTitleCacheJni, times(1))
                .updateLayer(
                        eq(mNativePtr),
                        eq(TAB_ID),
                        anyInt(),
                        anyInt(),
                        eq(false),
                        eq(false),
                        eq(false));

        mLayerTitleCache.removeTabTitle(TAB_ID);
        mLayerTitleCache.ensureTitleBuilt(TAB_ID);
        verify(mTabModelSelector, times(2)).getTabById(TAB_ID);
        // Initial build, removal (ID_NULL), and rebuild.
        verify(mLayerTitleCacheJni, times(3))
                .updateLayer(
                        eq(mNativePtr),
                        eq(TAB_ID),
                        anyInt(),
                        anyInt(),
                        eq(false),
                        eq(false),
                        eq(false));
    }

    @Test
    public void testEnsureGroupTitleBuilt_BuildsOnlyWhenUncached() {
        TabGroupId tabGroupId = TabGroupId.generateNew();
        when(mTabModelSelector.getModel(/* incognito= */ true)).thenReturn(mIncognitoModel);
        when(mIncognitoModel.containsTabGroup(tabGroupId)).thenReturn(true);
        when(mIncognitoModel.getTabGroupTitle(tabGroupId)).thenReturn("Group");
        when(mIncognitoModel.getTabGroupColor(tabGroupId)).thenReturn(TabGroupColorId.GREY);

        mLayerTitleCache.ensureGroupTitleBuilt(tabGroupId, /* incognito= */ true);
        mLayerTitleCache.ensureGroupTitleBuilt(tabGroupId, /* incognito= */ true);
        verify(mIncognitoModel, times(1)).getTabGroupTitle(tabGroupId);
        verify(mLayerTitleCacheJni, times(1))
                .updateGroupLayer(
                        eq(mNativePtr),
                        eq(tabGroupId),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        eq(true),
                        eq(false));

        mLayerTitleCache.removeGroupTitle(tabGroupId);
        mLayerTitleCache.ensureGroupTitleBuilt(tabGroupId, /* incognito= */ true);
        verify(mIncognitoModel, times(2)).getTabGroupTitle(tabGroupId);
        // Initial build and rebuild; removeGroupTitle() passes isIncognito = false.
        verify(mLayerTitleCacheJni, times(2))
                .updateGroupLayer(
                        eq(mNativePtr),
                        eq(tabGroupId),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        eq(true),
                        eq(false));
    }
}
