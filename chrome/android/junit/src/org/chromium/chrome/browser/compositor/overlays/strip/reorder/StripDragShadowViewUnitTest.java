// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip.reorder;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.res.Resources;
import android.graphics.Bitmap;
import android.graphics.drawable.BitmapDrawable;
import android.util.Size;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup.LayoutParams;
import android.widget.ImageView;
import android.widget.TextView;

import androidx.annotation.ColorInt;
import androidx.annotation.ColorRes;
import androidx.test.ext.junit.rules.ActivityScenarioRule;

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
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.Promise;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabFavicon;
import org.chromium.chrome.browser.tab_ui.MultiThumbnailCardProvider;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tab_ui.TabThumbnailView;
import org.chromium.chrome.browser.tab_ui.ThumbnailProvider.MultiThumbnailMetadata;
import org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tasks.tab_management.TabGridCardUtils;
import org.chromium.chrome.browser.tasks.tab_management.TabUiThemeUtil;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabListDataProvider;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupColorPickerUtils;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tab_groups.TabGroupsFeatureMap;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.test.util.MockitoHelper;
import org.chromium.url.JUnitTestGURLs;

import java.util.List;

/** Unit tests for {@link StripDragShadowView}. */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures({TabGroupsFeatureMap.UPDATE_TAB_GROUP_COLORS})
public class StripDragShadowViewUnitTest {
    private static final int TAB_ID = 10;

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Captor private ArgumentCaptor<Callback<Bitmap>> mGetThumbnailCallbackCaptor;
    @Captor private ArgumentCaptor<MultiThumbnailMetadata> mMetadataCaptor;

    @Mock private BrowserControlsStateProvider mMockBrowserControlsStateProvider;
    @Mock private MultiThumbnailCardProvider mMockMultiThumbnailCardProvider;
    @Mock private TabModelSelector mMockTabModelSelector;
    @Mock private StripDragShadowView.ShadowUpdateHost mMockShadowUpdateHost;
    @Mock private TabListDataProvider mMockDataProvider;

    @Mock private TabContentManager mMockTabContentManager;
    @Mock private TabModel mMockTabModel;
    @Mock private Tab mMockTab;
    @Mock private Tab mMockLiveTab;
    @Mock private Tab mMockClosingTab;
    @Mock private TabFavicon mMockTabFavicon;
    @Mock private Bitmap mMockThumbnailBitmap;
    @Mock private Bitmap mMockOriginalFaviconBitmap;
    @Mock private Bitmap mMockHistoryFaviconBitmap;

    private Activity mActivity;
    private StripDragShadowView mStripDragShadowView;

    private View mCardView;
    private TextView mTitleView;
    private ImageView mFaviconView;
    private TabThumbnailView mThumbnailView;

    @Before
    public void setUp() {
        mActivityScenarioRule
                .getScenario()
                .onActivity(
                        activity -> {
                            mActivity = activity;
                            mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
                        });

        lenient().when(mMockTab.getId()).thenReturn(TAB_ID);
        lenient().when(mMockTab.getUrl()).thenReturn(JUnitTestGURLs.URL_1);

        mStripDragShadowView =
                (StripDragShadowView)
                        mActivity
                                .getLayoutInflater()
                                .inflate(R.layout.strip_drag_shadow_view, null);
        mStripDragShadowView.initialize(
                mMockBrowserControlsStateProvider,
                mMockMultiThumbnailCardProvider,
                mMockTabContentManager,
                mMockTabModelSelector,
                mMockShadowUpdateHost,
                /* dataProvider= */ null);

        mCardView = mStripDragShadowView.findViewById(R.id.card_view);
        mTitleView = mStripDragShadowView.findViewById(R.id.tab_title);
        mFaviconView = mStripDragShadowView.findViewById(R.id.tab_favicon);
        mThumbnailView = mStripDragShadowView.findViewById(R.id.tab_thumbnail);

        mActivity.setContentView(mStripDragShadowView);
    }

    @Test
    public void testSetTab() {
        mStripDragShadowView.prepareForTabDrag(mMockTab, 0);

        assertEquals(
                "Should have set Tab on drag start.",
                mMockTab,
                mStripDragShadowView.getTabForTesting());
        verify(mMockTab).addObserver(any());
    }

    @Test
    public void testClear() {
        mStripDragShadowView.prepareForTabDrag(mMockTab, 0);

        mStripDragShadowView.clear();

        assertNull(
                "Should no longer be tied to Tab on drag end.",
                mStripDragShadowView.getTabForTesting());
        verify(mMockTab).removeObserver(any());
    }

    @Test
    @Config(qualifiers = "w640dp-h360dp")
    public void testUpdate_LayoutSize_Landscape() {
        mStripDragShadowView.prepareForTabDrag(mMockTab, 0);

        int expectedWidth = StripDragShadowView.WIDTH_DP;
        int expectedHeight =
                TabGridCardUtils.deriveGridCardHeight(
                        expectedWidth, mActivity, mMockBrowserControlsStateProvider);
        LayoutParams layoutParams = mStripDragShadowView.getLayoutParams();
        assertEquals("Unexpected view width.", expectedWidth, layoutParams.width);
        assertEquals("Unexpected view height.", expectedHeight, layoutParams.height);
    }

    @Test
    @Config(qualifiers = "w640dp-h360dp-xhdpi")
    public void testUpdate_LayoutSize_Landscape_HighDensity() {
        mStripDragShadowView.prepareForTabDrag(mMockTab, 0);

        float density = mActivity.getResources().getDisplayMetrics().density;
        int expectedWidth = (int) (density * StripDragShadowView.WIDTH_DP);
        int expectedHeight =
                TabGridCardUtils.deriveGridCardHeight(
                        expectedWidth, mActivity, mMockBrowserControlsStateProvider);
        assertTrue(expectedHeight > StripDragShadowView.HEIGHT_DP);
        assertTrue(expectedHeight < density * StripDragShadowView.HEIGHT_DP);
        LayoutParams layoutParams = mStripDragShadowView.getLayoutParams();
        assertEquals("Unexpected view width.", expectedWidth, layoutParams.width);
        assertEquals("Unexpected view height.", expectedHeight, layoutParams.height);
    }

    @Test
    @Config(qualifiers = "w360dp-h640dp")
    public void testUpdate_LayoutSize_Portrait() {
        mStripDragShadowView.prepareForTabDrag(mMockTab, 0);

        int expectedHeight = StripDragShadowView.HEIGHT_DP;
        int expectedWidth =
                TabGridCardUtils.deriveGridCardWidth(
                        expectedHeight, mActivity, mMockBrowserControlsStateProvider);
        LayoutParams layoutParams = mStripDragShadowView.getLayoutParams();
        assertEquals("Unexpected view width.", expectedWidth, layoutParams.width);
        assertEquals("Unexpected view height.", expectedHeight, layoutParams.height);
    }

    @Test
    public void testUpdate_LayoutSize_Expand() {
        mStripDragShadowView.prepareForTabDrag(mMockTab, 0);
        assertNull("Should not be animating.", mStripDragShadowView.getRunningAnimatorForTesting());

        mStripDragShadowView.expand();

        Resources resources = mActivity.getResources();
        int expectedWidth = 0;
        int expectedHeight =
                resources.getDimensionPixelSize(R.dimen.tab_grid_card_header_height)
                        + (2 * resources.getDimensionPixelSize(R.dimen.tab_grid_card_margin));
        LayoutParams layoutParams = mStripDragShadowView.getLayoutParams();
        assertEquals("Unexpected view width.", expectedWidth, layoutParams.width);
        assertEquals("Unexpected view height.", expectedHeight, layoutParams.height);
        assertEquals("Unexpected measured width.", expectedWidth, mStripDragShadowView.getWidth());
        assertEquals(
                "Unexpected measured height.", expectedHeight, mStripDragShadowView.getHeight());
        assertNotNull("Should be animating.", mStripDragShadowView.getRunningAnimatorForTesting());
        verify(mMockShadowUpdateHost, never()).requestUpdate();
    }

    @Test
    public void testExpand_Unattached_MeasuresLaysOutAndRequestsUpdate() {
        StripDragShadowView unattachedShadowView =
                (StripDragShadowView)
                        LayoutInflater.from(mActivity)
                                .inflate(R.layout.strip_drag_shadow_view, null);
        unattachedShadowView.initialize(
                mMockBrowserControlsStateProvider,
                mMockMultiThumbnailCardProvider,
                mMockTabContentManager,
                mMockTabModelSelector,
                mMockShadowUpdateHost,
                /* dataProvider= */ null);

        int sourceWidthPx = 120;
        unattachedShadowView.prepareForTabDrag(mMockTab, sourceWidthPx);
        unattachedShadowView.expand();

        Resources resources = mActivity.getResources();
        int expectedHeight =
                resources.getDimensionPixelSize(R.dimen.tab_grid_card_header_height)
                        + (2 * resources.getDimensionPixelSize(R.dimen.tab_grid_card_margin));
        assertNull("Shadow view should remain unattached.", unattachedShadowView.getParent());
        assertEquals("Unexpected width.", sourceWidthPx, unattachedShadowView.getWidth());
        assertEquals("Unexpected height.", expectedHeight, unattachedShadowView.getHeight());
        verify(mMockShadowUpdateHost, times(1)).requestUpdate();
    }

    @Test
    public void testUpdate_HistoryFavicon_UnattachedReMeasuresAndLaysOut() {
        StripDragShadowView unattachedShadowView =
                (StripDragShadowView)
                        LayoutInflater.from(mActivity)
                                .inflate(R.layout.strip_drag_shadow_view, null);
        unattachedShadowView.initialize(
                mMockBrowserControlsStateProvider,
                mMockMultiThumbnailCardProvider,
                mMockTabContentManager,
                mMockTabModelSelector,
                mMockShadowUpdateHost,
                /* dataProvider= */ null);
        ImageView faviconView = unattachedShadowView.findViewById(R.id.tab_favicon);
        assertNull("Shadow view should remain unattached.", unattachedShadowView.getParent());

        TabFavicon.setInstanceForTesting(mMockTabFavicon);
        Promise<Bitmap> faviconPromise = new Promise<>();
        when(mMockTabFavicon.getFaviconOrFallback()).thenReturn(faviconPromise);
        when(mMockTab.getUrl()).thenReturn(null);

        unattachedShadowView.prepareForTabDrag(mMockTab, /* sourceWidthPx= */ 120);
        assertFalse(unattachedShadowView.isLayoutRequested());

        Bitmap fetchedBitmap = Bitmap.createBitmap(48, 16, Bitmap.Config.ARGB_8888);
        faviconPromise.fulfill(fetchedBitmap);
        ShadowLooper.idleMainLooper();

        assertNull("Shadow view should remain unattached.", unattachedShadowView.getParent());
        assertFalse(
                "Off-tree shadow view should clear pending layout request after async fetch.",
                unattachedShadowView.isLayoutRequested());
        assertFalse(
                "Off-tree favicon view should clear pending layout request after async fetch.",
                faviconView.isLayoutRequested());
        verify(mMockShadowUpdateHost, times(1)).requestUpdate();
    }

    @Test
    public void testUpdate_ThumbnailRequestSuccess() {
        mStripDragShadowView.prepareForTabDrag(mMockTab, 0);

        verify(mMockTabContentManager)
                .getTabThumbnailWithCallback(
                        eq(TAB_ID), any(Size.class), mGetThumbnailCallbackCaptor.capture());

        mGetThumbnailCallbackCaptor.getValue().onResult(mMockThumbnailBitmap);
        assertEquals(
                "Should be using returned thumbnail.",
                ((BitmapDrawable) mThumbnailView.getDrawable()).getBitmap(),
                mMockThumbnailBitmap);
    }

    @Test
    public void testUpdate_ThumbnailRequestFailure() {
        mStripDragShadowView.prepareForTabDrag(mMockTab, 0);
        verify(mMockTabContentManager)
                .getTabThumbnailWithCallback(
                        eq(TAB_ID), any(Size.class), mGetThumbnailCallbackCaptor.capture());

        mGetThumbnailCallbackCaptor.getValue().onResult(null);
        assertEquals(
                "Should be using default thumbnail.",
                mThumbnailView.getIconDrawableForTesting(),
                mThumbnailView.getDrawable());
    }

    @Test
    public void testUpdate_GroupThumbnailRequest() {
        when(mMockTabModelSelector.getModel(anyBoolean())).thenReturn(mMockTabModel);
        when(mMockTab.getTabGroupId()).thenReturn(TabGroupId.generateNew());
        mStripDragShadowView.prepareForGroupDrag(mMockTab, 0);

        // Verify we only request the group thumbnail, and not a single tab thumbnail.
        verify(mMockTabContentManager, never()).getTabThumbnailWithCallback(anyInt(), any(), any());
        verify(mMockMultiThumbnailCardProvider)
                .getTabThumbnailWithCallback(
                        any(MultiThumbnailMetadata.class),
                        any(Size.class),
                        eq(false),
                        MockitoHelper.anyCallback());
    }

    @Test
    public void testUpdate_OriginalFavicon() {
        TabFavicon.setInstanceForTesting(mMockTabFavicon);
        when(mMockTabFavicon.getFavicon(anyBoolean())).thenReturn(mMockOriginalFaviconBitmap);

        mStripDragShadowView.prepareForTabDrag(mMockTab, 0);
        assertEquals(
                "Should be using original favicon.",
                mMockOriginalFaviconBitmap,
                ((BitmapDrawable) mFaviconView.getDrawable()).getBitmap());
        verify(mMockTabFavicon, never()).getFaviconOrFallback();
    }

    @Test
    public void testUpdate_HistoryFavicon() {
        TabFavicon.setInstanceForTesting(mMockTabFavicon);
        Promise<Bitmap> faviconPromise = new Promise<>();
        when(mMockTabFavicon.getFaviconOrFallback()).thenReturn(faviconPromise);

        // Assume there is no cached favicon.
        mStripDragShadowView.prepareForTabDrag(mMockTab, 0);
        assertNotEquals(
                "Should not yet be using favicon from history.",
                mMockHistoryFaviconBitmap,
                ((BitmapDrawable) mFaviconView.getDrawable()).getBitmap());

        // Fulfill the fetch.
        faviconPromise.fulfill(mMockHistoryFaviconBitmap);
        ShadowLooper.idleMainLooper();
        assertEquals(
                "Should be using favicon from history.",
                mMockHistoryFaviconBitmap,
                ((BitmapDrawable) mFaviconView.getDrawable()).getBitmap());
        verify(mMockShadowUpdateHost, atLeastOnce()).requestUpdate();
    }

    @Test
    public void testUpdate_HistoryFavicon_StaleResultIgnored() {
        TabFavicon.setInstanceForTesting(mMockTabFavicon);
        Promise<Bitmap> faviconPromise = new Promise<>();
        when(mMockTabFavicon.getFaviconOrFallback()).thenReturn(faviconPromise);

        mStripDragShadowView.prepareForTabDrag(mMockTab, 0);
        mStripDragShadowView.clear();

        // Fulfill the fetch after the drag has ended.
        faviconPromise.fulfill(mMockHistoryFaviconBitmap);
        ShadowLooper.idleMainLooper();
        assertNull(
                "Favicon should remain cleared.",
                ((BitmapDrawable) mFaviconView.getDrawable()).getBitmap());
    }

    @Test
    public void testUpdate_DefaultFavicon_UsesIncognitoBranded() {
        when(mMockTab.isIncognitoBranded()).thenReturn(false);
        mStripDragShadowView.prepareForTabDrag(mMockTab, /* sourceWidthPx= */ 0);
        Bitmap unbrandedFavicon = ((BitmapDrawable) mFaviconView.getDrawable()).getBitmap();

        when(mMockTab.isIncognitoBranded()).thenReturn(true);
        mStripDragShadowView.prepareForTabDrag(mMockTab, /* sourceWidthPx= */ 0);
        Bitmap incognitoFavicon = ((BitmapDrawable) mFaviconView.getDrawable()).getBitmap();

        assertNotNull(unbrandedFavicon);
        assertNotNull(incognitoFavicon);
        assertNotSame(
                "Default favicon theme should follow Incognito branding.",
                unbrandedFavicon,
                incognitoFavicon);
        verify(mMockTab, never()).isIncognito();
        verify(mMockTab, never()).isOffTheRecord();
    }

    @Test
    public void testUpdate_TabTinting_Standard() {
        testUpdate_TabTinting(/* incognito= */ false);
    }

    @Test
    public void testUpdate_TabTinting_Incognito() {
        testUpdate_TabTinting(/* incognito= */ true);
    }

    private void testUpdate_TabTinting(boolean incognito) {
        when(mMockTab.isIncognitoBranded()).thenReturn(incognito);
        mStripDragShadowView.prepareForTabDrag(mMockTab, 0);

        // Verify card color
        @ColorRes
        int expectedBackgroundColor = TabUiThemeUtil.getDraggedTabBackgroundColor(mActivity);
        assertEquals(
                "Unexpected card color.",
                expectedBackgroundColor,
                mCardView.getBackgroundTintList().getDefaultColor());

        // Verify text color
        @ColorRes
        int expectedTextColor =
                mActivity
                        .getColorStateList(
                                incognito
                                        ? R.color.compositor_tab_title_bar_text_incognito
                                        : R.color.compositor_tab_title_bar_text)
                        .getDefaultColor();
        assertEquals("Unexpected text color.", expectedTextColor, mTitleView.getCurrentTextColor());
    }

    @Test
    public void testUpdate_GroupTinting_Standard() {
        testUpdate_GroupTinting(/* incognito= */ false);
    }

    @Test
    public void testUpdate_GroupTinting_Incognito() {
        testUpdate_GroupTinting(/* incognito= */ true);
    }

    @Test
    public void testPrepareForGroupDrag_NonIncognitoOtrTab_UsesOtrModelAndUnbrandedStyling() {
        @TabGroupColorId int colorId = TabGroupColorId.GREY;
        when(mMockTabModelSelector.getModel(true)).thenReturn(mMockTabModel);
        when(mMockTab.getTabGroupId()).thenReturn(TabGroupId.generateNew());
        when(mMockTab.isOffTheRecord()).thenReturn(true);
        when(mMockTab.isIncognitoBranded()).thenReturn(false);
        when(mMockTabModel.getTabGroupColorWithFallback(any(TabGroupId.class))).thenReturn(colorId);

        mStripDragShadowView.prepareForGroupDrag(mMockTab, 0);

        verify(mMockTabModelSelector).getModel(true);
        verify(mMockTabModelSelector, never()).getModel(false);
        @ColorInt
        int expectedGroupColor =
                TabGroupColorPickerUtils.getTabGroupColorPickerItemColor(
                        mActivity, colorId, /* isIncognito= */ false);
        assertEquals(
                "Unexpected card color.",
                expectedGroupColor,
                mCardView.getBackgroundTintList().getDefaultColor());
    }

    private void testUpdate_GroupTinting(boolean incognito) {
        @TabGroupColorId int colorId = TabGroupColorId.GREY;
        when(mMockTabModelSelector.getModel(anyBoolean())).thenReturn(mMockTabModel);
        when(mMockTab.getTabGroupId()).thenReturn(TabGroupId.generateNew());
        when(mMockTab.isIncognitoBranded()).thenReturn(incognito);
        when(mMockTabModel.getTabGroupColorWithFallback(any(TabGroupId.class))).thenReturn(colorId);
        mStripDragShadowView.prepareForGroupDrag(mMockTab, 0);

        // Verify card color
        @ColorInt
        int expectedGroupColor =
                TabGroupColorPickerUtils.getTabGroupColorPickerItemColor(
                        mActivity, colorId, incognito);
        assertEquals(
                "Unexpected card color.",
                expectedGroupColor,
                mCardView.getBackgroundTintList().getDefaultColor());

        // Verify text color
        @ColorInt
        int expectedTextColor =
                TabGroupColorPickerUtils.getTabGroupColorPickerItemTextColor(
                        mActivity, colorId, incognito);
        assertEquals("Unexpected text color.", expectedTextColor, mTitleView.getCurrentTextColor());
    }

    @Test
    public void testPrepareForTabDrag_CustomTitle() {
        mStripDragShadowView.initialize(
                mMockBrowserControlsStateProvider,
                mMockMultiThumbnailCardProvider,
                mMockTabContentManager,
                mMockTabModelSelector,
                mMockShadowUpdateHost,
                /* dataProvider= */ null);

        when(mMockTab.getTitle()).thenReturn("Custom Tab Title");
        mStripDragShadowView.prepareForTabDrag(mMockTab, /* sourceWidthPx= */ 0);

        assertEquals("Custom Tab Title", mTitleView.getText().toString());
    }

    @Test
    public void testPrepareForTabDrag_EmptyTabTitle() {
        mStripDragShadowView.initialize(
                mMockBrowserControlsStateProvider,
                mMockMultiThumbnailCardProvider,
                mMockTabContentManager,
                mMockTabModelSelector,
                mMockShadowUpdateHost,
                /* dataProvider= */ null);

        when(mMockTab.getTitle()).thenReturn("");
        mStripDragShadowView.prepareForTabDrag(mMockTab, /* sourceWidthPx= */ 0);

        assertEquals(
                mActivity.getString(R.string.tab_loading_default_title),
                mTitleView.getText().toString());
    }

    @Test
    public void testPrepareForGroupDrag_CustomTitle() {
        mStripDragShadowView.initialize(
                mMockBrowserControlsStateProvider,
                mMockMultiThumbnailCardProvider,
                mMockTabContentManager,
                mMockTabModelSelector,
                mMockShadowUpdateHost,
                /* dataProvider= */ null);

        TabGroupId tabGroupId = TabGroupId.generateNew();
        when(mMockTabModelSelector.getModel(anyBoolean())).thenReturn(mMockTabModel);
        when(mMockTab.getTabGroupId()).thenReturn(tabGroupId);
        when(mMockTabModel.getTabGroupColorWithFallback(tabGroupId))
                .thenReturn(TabGroupColorId.GREY);

        mStripDragShadowView.prepareForGroupDrag(mMockTab, /* sourceWidthPx= */ 0);

        assertNotNull("Group title text should not be null.", mTitleView.getText());
    }

    @Test
    public void testPrepareForGroupDrag_FromProvider_CustomTitleAndColor() {
        mStripDragShadowView.initialize(
                mMockBrowserControlsStateProvider,
                mMockMultiThumbnailCardProvider,
                mMockTabContentManager,
                mMockTabModelSelector,
                mMockShadowUpdateHost,
                mMockDataProvider);

        TabGroupId tabGroupId = TabGroupId.generateNew();
        lenient().when(mMockTabModelSelector.getModel(anyBoolean())).thenReturn(mMockTabModel);
        lenient()
                .when(mMockTabModel.getTabGroupColorWithFallback(tabGroupId))
                .thenReturn(TabGroupColorId.RED);
        lenient().when(mMockTabModel.getTabGroupTitle(tabGroupId)).thenReturn("Stale Model Title");
        lenient().when(mMockTab.isOffTheRecord()).thenReturn(true);
        when(mMockTab.getTabGroupId()).thenReturn(tabGroupId);
        when(mMockTab.isIncognitoBranded()).thenReturn(false);
        when(mMockDataProvider.getTabGroupColor(tabGroupId)).thenReturn(TabGroupColorId.BLUE);
        when(mMockDataProvider.getTabGroupTitle(tabGroupId)).thenReturn("Provider Title");

        mStripDragShadowView.prepareForGroupDrag(mMockTab, /* sourceWidthPx= */ 0);

        verifyNoInteractions(mMockTabModelSelector);
        @ColorInt
        int expectedGroupColor =
                TabGroupColorPickerUtils.getTabGroupColorPickerItemColor(
                        mActivity, TabGroupColorId.BLUE, /* isIncognito= */ false);
        assertEquals(
                "Unexpected card color.",
                expectedGroupColor,
                mCardView.getBackgroundTintList().getDefaultColor());
        @ColorInt
        int expectedTextColor =
                TabGroupColorPickerUtils.getTabGroupColorPickerItemTextColor(
                        mActivity, TabGroupColorId.BLUE, /* isIncognito= */ false);
        assertEquals("Unexpected text color.", expectedTextColor, mTitleView.getCurrentTextColor());
        assertEquals("Provider Title", mTitleView.getText().toString());
        verify(mMockMultiThumbnailCardProvider)
                .getTabThumbnailWithCallback(
                        mMetadataCaptor.capture(),
                        any(Size.class),
                        eq(false),
                        MockitoHelper.anyCallback());
        assertEquals(
                Integer.valueOf(TabGroupColorId.BLUE), mMetadataCaptor.getValue().tabGroupColor);
    }

    @Test
    public void testPrepareForGroupDrag_FromProvider_UnsetTitleCountsLiveTabs() {
        mStripDragShadowView.initialize(
                mMockBrowserControlsStateProvider,
                mMockMultiThumbnailCardProvider,
                mMockTabContentManager,
                mMockTabModelSelector,
                mMockShadowUpdateHost,
                mMockDataProvider);

        TabGroupId tabGroupId = TabGroupId.generateNew();
        lenient().when(mMockTabModelSelector.getModel(anyBoolean())).thenReturn(mMockTabModel);
        when(mMockTab.getTabGroupId()).thenReturn(tabGroupId);
        when(mMockTab.isIncognitoBranded()).thenReturn(true);
        when(mMockDataProvider.getTabGroupColor(tabGroupId)).thenReturn(TabGroupColorId.CYAN);
        when(mMockDataProvider.getTabGroupTitle(tabGroupId))
                .thenReturn(TabGroupTitleUtils.UNSET_TAB_GROUP_TITLE);
        when(mMockClosingTab.isClosing()).thenReturn(true);
        when(mMockDataProvider.getTabsInGroup(tabGroupId))
                .thenReturn(List.of(mMockTab, mMockClosingTab, mMockLiveTab));

        mStripDragShadowView.prepareForGroupDrag(mMockTab, /* sourceWidthPx= */ 0);

        verifyNoInteractions(mMockTabModelSelector);
        @ColorInt
        int expectedGroupColor =
                TabGroupColorPickerUtils.getTabGroupColorPickerItemColor(
                        mActivity, TabGroupColorId.CYAN, /* isIncognito= */ true);
        assertEquals(
                "Unexpected card color.",
                expectedGroupColor,
                mCardView.getBackgroundTintList().getDefaultColor());
        assertEquals(
                TabGroupTitleUtils.getDefaultTitle(mActivity, 2), mTitleView.getText().toString());
    }

    @Test
    public void testPrepareForTabDrag_NullLayoutParams() {
        StripDragShadowView unattachedShadowView =
                (StripDragShadowView)
                        LayoutInflater.from(mActivity)
                                .inflate(R.layout.strip_drag_shadow_view, null);
        unattachedShadowView.initialize(
                mMockBrowserControlsStateProvider,
                mMockMultiThumbnailCardProvider,
                mMockTabContentManager,
                mMockTabModelSelector,
                mMockShadowUpdateHost,
                /* dataProvider= */ null);

        when(mMockTab.getTitle()).thenReturn("Test Title");
        unattachedShadowView.prepareForTabDrag(mMockTab, /* sourceWidthPx= */ 0);

        assertNotNull(
                "Layout params should be initialized when null.",
                unattachedShadowView.getLayoutParams());
        TextView titleView = unattachedShadowView.findViewById(R.id.tab_title);
        assertEquals("Test Title", titleView.getText().toString());
    }

    @Test
    public void testPrepareForTabDrag_DefaultFavicon() {
        mStripDragShadowView.initialize(
                mMockBrowserControlsStateProvider,
                mMockMultiThumbnailCardProvider,
                mMockTabContentManager,
                mMockTabModelSelector,
                mMockShadowUpdateHost,
                /* dataProvider= */ null);

        when(mMockTab.getTitle()).thenReturn("Test Title");
        when(mMockTab.getUrl()).thenReturn(JUnitTestGURLs.NTP_URL);
        mStripDragShadowView.prepareForTabDrag(mMockTab, /* sourceWidthPx= */ 0);

        ImageView faviconView = mStripDragShadowView.findViewById(R.id.tab_favicon);
        assertNotNull("Default favicon should be populated.", faviconView.getDrawable());
    }
}
