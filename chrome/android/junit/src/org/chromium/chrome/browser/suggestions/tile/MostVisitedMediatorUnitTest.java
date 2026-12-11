// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.suggestions.tile;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyList;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.suggestions.tile.MostVisitedTilesProperties.CONTAINER_WRAPS_TILES;
import static org.chromium.chrome.browser.suggestions.tile.MostVisitedTilesProperties.HORIZONTAL_EDGE_PADDINGS;
import static org.chromium.chrome.browser.suggestions.tile.MostVisitedTilesProperties.HORIZONTAL_INTERVAL_PADDINGS;
import static org.chromium.chrome.browser.suggestions.tile.MostVisitedTilesProperties.IS_VISIBLE;

import android.content.Context;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.view.ContextThemeWrapper;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewGroup.LayoutParams;
import android.view.ViewGroup.MarginLayoutParams;
import android.widget.ImageView;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.native_page.ContextMenuManager;
import org.chromium.chrome.browser.ntp.NewTabPageUtils.LayoutType;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationConfigManager;
import org.chromium.chrome.browser.offlinepages.OfflinePageBridge;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.suggestions.SiteSuggestion;
import org.chromium.chrome.browser.suggestions.SuggestionsUiDelegate;
import org.chromium.chrome.browser.suggestions.mostvisited.MostVisitedSites;
import org.chromium.chrome.browser.user_education.UserEducationHelper;
import org.chromium.chrome.test.util.browser.suggestions.mostvisited.FakeMostVisitedSites;
import org.chromium.components.browser_ui.widget.displaystyle.HorizontalDisplayStyle;
import org.chromium.components.browser_ui.widget.displaystyle.UiConfig;
import org.chromium.components.browser_ui.widget.displaystyle.UiConfig.DisplayStyle;
import org.chromium.components.browser_ui.widget.displaystyle.VerticalDisplayStyle;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;

/** Tests for {@link MostVisitedTilesMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class MostVisitedMediatorUnitTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock UiConfig mUiConfig;
    @Mock Tile mTile;
    @Mock SiteSuggestion mData;
    @Mock TileRenderer mTileRenderer;
    @Mock UserEducationHelper mUserEducationHelper;
    @Mock SuggestionsUiDelegate mSuggestionsUiDelegate;
    @Mock ContextMenuManager mContextMenuManager;
    @Mock TileGroup.Delegate mTileGroupDelegate;
    @Mock OfflinePageBridge mOfflinePageBridge;
    @Mock private Profile mProfile;
    @Mock private Runnable mSnapshotTileGridChangedRunnable;
    @Mock private Runnable mTileCountChangedRunnable;
    @Mock private NtpCustomizationConfigManager mNtpCustomizationConfigManager;

    @Captor
    private ArgumentCaptor<NtpCustomizationConfigManager.HomepageStateListener>
            mHomepageStateListenerCaptor;

    private Context mContext;
    private Resources mResources;
    private FakeMostVisitedSites mMostVisitedSites;
    private PropertyModel mModel;
    private MostVisitedTilesMediator mMediator;
    private ViewGroup mMvTilesContainerLayout;
    private MostVisitedTilesLayout mMvTilesLayout;
    private SuggestionsTileView mTileView;

    private int mTileViewPaddingEdgePortrait;
    private int mTileViewPaddingLandscape;

    @Before
    public void setUp() {
        lenient().when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        UserPrefs.setPrefServiceForTesting(mProfile, PrefService.createForTesting());
        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        mResources = mContext.getResources();
        mResources.getDisplayMetrics().widthPixels = 1000;
        mModel = new PropertyModel(MostVisitedTilesProperties.ALL_KEYS);

        mTileViewPaddingEdgePortrait =
                mResources.getDimensionPixelSize(R.dimen.tile_view_padding_edge_portrait);
        mTileViewPaddingLandscape =
                mResources.getDimensionPixelSize(R.dimen.tile_view_padding_landscape);

        when(mUiConfig.getCurrentDisplayStyle())
                .thenReturn(
                        new DisplayStyle(
                                HorizontalDisplayStyle.REGULAR, VerticalDisplayStyle.REGULAR));

        when(mTile.getData()).thenReturn(mData);
        when(mTile.getTitle()).thenReturn("Title");
        when(mTile.getUrl()).thenReturn(JUnitTestGURLs.HTTP_URL);

        mMostVisitedSites = new FakeMostVisitedSites();
        doAnswer(
                        invocation -> {
                            mMostVisitedSites.setObserver(
                                    invocation.getArgument(0), invocation.<Integer>getArgument(1));
                            return null;
                        })
                .when(mTileGroupDelegate)
                .setMostVisitedSitesObserver(any(MostVisitedSites.Observer.class), anyInt());

        NtpCustomizationConfigManager.setInstanceForTesting(mNtpCustomizationConfigManager);
    }

    @Test
    public void testOnTileDataChanged() {
        createMediator();
        mMediator.onTileDataChanged();

        verify(mTileRenderer, atLeastOnce())
                .renderTileSection(anyList(), eq(mMvTilesLayout), any());
        verify(mSnapshotTileGridChangedRunnable, atLeastOnce()).run();
    }

    /** Verifies the container visibility should only depend on the toggle state. */
    @Test
    public void testOnMvtToggleChanged() {
        createMediator();
        verify(mNtpCustomizationConfigManager)
                .addListener(mHomepageStateListenerCaptor.capture(), eq(mContext), eq(false));
        NtpCustomizationConfigManager.HomepageStateListener listener =
                mHomepageStateListenerCaptor.getValue();

        verifyMvtSectionVisibility(
                listener,
                /* toggleIsOn= */ true,
                /* hasTiles= */ true,
                /* expectedVisibility= */ true);
        verifyMvtSectionVisibility(
                listener,
                /* toggleIsOn= */ false,
                /* hasTiles= */ true,
                /* expectedVisibility= */ false);
        verifyMvtSectionVisibility(
                listener,
                /* toggleIsOn= */ true,
                /* hasTiles= */ false,
                /* expectedVisibility= */ true);
        verifyMvtSectionVisibility(
                listener,
                /* toggleIsOn= */ false,
                /* hasTiles= */ false,
                /* expectedVisibility= */ false);
    }

    @Test
    public void testOnTileIconChanged() {
        createMediator();
        Drawable icon = new ColorDrawable(Color.RED);
        when(mTile.getIcon()).thenReturn(icon);
        mMediator.onTileIconChanged(mTile);

        ImageView iconView = mTileView.findViewById(R.id.tile_view_icon);
        Assert.assertEquals(icon, iconView.getDrawable());
        verify(mSnapshotTileGridChangedRunnable, atLeastOnce()).run();
    }

    @Test
    public void testOnTileOfflineBadgeVisibilityChanged() {
        createMediator();
        View offlineBadge = mTileView.findViewById(R.id.offline_badge);
        Assert.assertEquals(View.GONE, offlineBadge.getVisibility());

        when(mTile.isOfflineAvailable()).thenReturn(true);
        mMediator.onTileOfflineBadgeVisibilityChanged(mTile);

        Assert.assertEquals(View.VISIBLE, offlineBadge.getVisibility());
        verify(mSnapshotTileGridChangedRunnable, atLeastOnce()).run();
    }

    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void testSetPortraitPaddings_NotSmallDevice() {
        mResources.getConfiguration().orientation = Configuration.ORIENTATION_PORTRAIT;
        createMediator();
        mMediator.onTileDataChanged();

        Assert.assertEquals(
                mTileViewPaddingEdgePortrait, (int) mModel.get(HORIZONTAL_EDGE_PADDINGS));

        int tileViewWidth = mResources.getDimensionPixelOffset(R.dimen.tile_view_width);
        int lateralMarginSum =
                mResources.getDimensionPixelSize(R.dimen.mvt_container_lateral_margin) * 2;
        Assert.assertEquals(
                (int)
                        ((mResources.getDisplayMetrics().widthPixels
                                        - lateralMarginSum
                                        - mModel.get(HORIZONTAL_EDGE_PADDINGS)
                                        - tileViewWidth * 4.5)
                                / 4),
                (int) mModel.get(HORIZONTAL_INTERVAL_PADDINGS));
    }

    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void testSetPortraitPaddings_SmallDevice() {
        mResources.getConfiguration().orientation = Configuration.ORIENTATION_PORTRAIT;
        when(mUiConfig.getCurrentDisplayStyle())
                .thenReturn(
                        new DisplayStyle(HorizontalDisplayStyle.NARROW, VerticalDisplayStyle.FLAT));
        createMediator();
        mMediator.onTileDataChanged();

        Assert.assertEquals(
                mTileViewPaddingEdgePortrait, (int) mModel.get(HORIZONTAL_EDGE_PADDINGS));
        int tileViewWidth = mResources.getDimensionPixelOffset(R.dimen.tile_view_width_condensed);
        int lateralMarginSum =
                mResources.getDimensionPixelSize(R.dimen.mvt_container_lateral_margin) * 2;
        Assert.assertEquals(
                Integer.max(
                        0,
                        (int)
                                ((mResources.getDisplayMetrics().widthPixels
                                                - lateralMarginSum
                                                - mModel.get(HORIZONTAL_EDGE_PADDINGS)
                                                - tileViewWidth * 4.5)
                                        / 4)),
                (int) mModel.get(HORIZONTAL_INTERVAL_PADDINGS));
    }

    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void testSetLandscapePaddings() {
        mResources.getConfiguration().orientation = Configuration.ORIENTATION_LANDSCAPE;
        createMediator();
        mMediator.onTileDataChanged();

        Assert.assertEquals(mTileViewPaddingLandscape, (int) mModel.get(HORIZONTAL_EDGE_PADDINGS));
        Assert.assertEquals(
                mTileViewPaddingLandscape, (int) mModel.get(HORIZONTAL_INTERVAL_PADDINGS));
    }

    @Test
    public void testDestroy() {
        createMediator();
        Assert.assertEquals(1, mMvTilesLayout.getTileCount());

        mMediator.destroy();

        Assert.assertEquals(0, mMvTilesLayout.getTileCount());
        Assert.assertEquals(0, mMvTilesLayout.getChildCount());
    }

    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void testUpdateTilesView_Tablet() {
        int expectedTileViewEdgePadding =
                mResources.getDimensionPixelSize(R.dimen.tile_view_padding_edge_tablet);
        int expectedTileViewIntervalPadding =
                mResources.getDimensionPixelSize(R.dimen.tile_view_padding_interval_tablet);
        mResources.getConfiguration().orientation = Configuration.ORIENTATION_PORTRAIT;
        createMediator(/* isLff= */ true);
        mMediator.onTileDataChanged();
        Assert.assertEquals(
                "The horizontal edge padding passed to the model is wrong",
                expectedTileViewEdgePadding,
                (int) mModel.get(HORIZONTAL_EDGE_PADDINGS));
        Assert.assertEquals(
                "The horizontal interval padding passed to the model is wrong",
                expectedTileViewIntervalPadding,
                (int) mModel.get(HORIZONTAL_INTERVAL_PADDINGS));

        mResources.getConfiguration().orientation = Configuration.ORIENTATION_LANDSCAPE;
        createMediator(/* isLff= */ true);
        mMediator.onTileDataChanged();
        Assert.assertEquals(
                "The horizontal edge padding passed to the model is wrong",
                expectedTileViewEdgePadding,
                (int) mModel.get(HORIZONTAL_EDGE_PADDINGS));
        Assert.assertEquals(
                "The horizontal interval padding passed to the model is wrong",
                expectedTileViewIntervalPadding,
                (int) mModel.get(HORIZONTAL_INTERVAL_PADDINGS));
    }

    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void testUpdateTilesView_Phone() {
        mResources.getConfiguration().orientation = Configuration.ORIENTATION_PORTRAIT;
        createMediator(/* isLff= */ false);
        mMediator.onTileDataChanged();
        // tile_view_padding_edge_portrait
        Assert.assertEquals(
                "The horizontal edge padding passed to the model is wrong",
                mTileViewPaddingEdgePortrait,
                (int) mModel.get(HORIZONTAL_EDGE_PADDINGS));

        mResources.getConfiguration().orientation = Configuration.ORIENTATION_LANDSCAPE;
        createMediator(/* isLff= */ false);
        mMediator.onTileDataChanged();
        Assert.assertEquals(
                "The horizontal edge padding passed to the model is wrong",
                mTileViewPaddingLandscape,
                (int) mModel.get(HORIZONTAL_EDGE_PADDINGS));
    }

    /**
     * Verifies that the container is visible if and only if the MVT toggle is on. The presence of
     * tiles should have no effect.
     */
    @Test
    public void testMvtContainerOnTileCountChanged() {
        createMediator();
        verifyMvtSectionVisibility(
                /* listener= */ null,
                /* toggleIsOn= */ true,
                /* hasTiles= */ true,
                /* expectedVisibility= */ true);
        verifyMvtSectionVisibility(
                /* listener= */ null,
                /* toggleIsOn= */ false,
                /* hasTiles= */ true,
                /* expectedVisibility= */ false);
        verifyMvtSectionVisibility(
                /* listener= */ null,
                /* toggleIsOn= */ true,
                /* hasTiles= */ false,
                /* expectedVisibility= */ true);
        verifyMvtSectionVisibility(
                /* listener= */ null,
                /* toggleIsOn= */ false,
                /* hasTiles= */ false,
                /* expectedVisibility= */ false);
    }

    private void verifyMvtSectionVisibility(
            NtpCustomizationConfigManager.HomepageStateListener listener,
            boolean toggleIsOn,
            boolean hasTiles,
            boolean expectedVisibility) {
        if (hasTiles) {
            mMostVisitedSites.setTileSuggestions(JUnitTestGURLs.HTTP_URL.getSpec());
        } else {
            mMostVisitedSites.setTileSuggestions(new ArrayList<>());
        }

        when(mNtpCustomizationConfigManager.getPrefIsMvtToggleOn()).thenReturn(toggleIsOn);

        if (listener == null) {
            mMediator.onTileCountChanged();
        } else {
            listener.onMvtToggleChanged();
        }

        Assert.assertEquals(expectedVisibility, mModel.get(IS_VISIBLE));
    }

    @Test
    public void testAddAndRemoveListener() {
        createMediator();
        verify(mNtpCustomizationConfigManager).addListener(any(), eq(mContext), eq(false));

        mMediator.destroy();
        verify(mNtpCustomizationConfigManager).removeListener(any());
    }

    @Test
    public void testUpdateMvtWidth_Tablet() {
        createMediator(/* isLff= */ true);
        int totalWidth = 1000;
        ViewGroup.MarginLayoutParams marginLayoutParams =
                new ViewGroup.MarginLayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        mMvTilesContainerLayout.setLayoutParams(marginLayoutParams);
        int lateralMargin = mResources.getDimensionPixelSize(R.dimen.mvt_container_lateral_margin);
        int mvtWidth = totalWidth - (lateralMargin * 2);
        Assert.assertTrue(mMvTilesLayout.contentFitsOnLff(mvtWidth));

        mMediator.updateMvtWidth(totalWidth, mvtWidth);
        verifyLayoutParams(marginLayoutParams, LayoutParams.WRAP_CONTENT, lateralMargin);

        // Test case of narrow window on LFF devices, where the content doesn't fit.
        int lateralMarginNarrowWindowTablet =
                mResources.getDimensionPixelSize(
                        R.dimen.ntp_search_box_lateral_margin_narrow_window_tablet);
        int mvtWidthNarrow =
                2 * mResources.getDimensionPixelSize(R.dimen.tile_view_padding_edge_tablet)
                        + mMvTilesLayout.getTabletContentWidth()
                        - 1;
        int totalWidthNarrow = mvtWidthNarrow + (lateralMarginNarrowWindowTablet * 2);
        Assert.assertFalse(mMvTilesLayout.contentFitsOnLff(mvtWidthNarrow));

        mMediator.updateMvtWidth(totalWidthNarrow, mvtWidthNarrow);
        verifyLayoutParams(marginLayoutParams, mvtWidthNarrow, lateralMarginNarrowWindowTablet);
    }

    @Test
    public void testUpdateMvtWidth_Phone() {
        createMediator(/* isLff= */ false);
        int totalWidth = 1000;
        ViewGroup.MarginLayoutParams marginLayoutParams =
                new ViewGroup.MarginLayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        mMvTilesContainerLayout.setLayoutParams(marginLayoutParams);

        int lateralMargin = mResources.getDimensionPixelSize(R.dimen.mvt_container_lateral_margin);
        mMediator.updateMvtWidth(totalWidth, totalWidth - (lateralMargin * 2));
        verifyLayoutParams(marginLayoutParams, totalWidth - (lateralMargin * 2), lateralMargin);
    }

    @Test
    public void testContainerWrapsTiles_DefaultLayout() {
        createMediator(/* isLff= */ true);
        Assert.assertFalse(mModel.get(CONTAINER_WRAPS_TILES));

        createMediator(/* isLff= */ false);
        Assert.assertFalse(mModel.get(CONTAINER_WRAPS_TILES));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.NTP_AURORA_V2 + ":layout_type/" + LayoutType.BESIDE_MVT})
    public void testContainerWrapsTiles_BesideMvt() {
        createMediator(/* isLff= */ true);
        Assert.assertTrue(mModel.get(CONTAINER_WRAPS_TILES));

        createMediator(/* isLff= */ false);
        Assert.assertFalse(mModel.get(CONTAINER_WRAPS_TILES));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.NTP_AURORA_V2 + ":layout_type/" + LayoutType.INSIDE_MVT})
    public void testContainerWrapsTiles_InsideMvt() {
        createMediator(/* isLff= */ true);
        Assert.assertTrue(mModel.get(CONTAINER_WRAPS_TILES));

        createMediator(/* isLff= */ false);
        Assert.assertFalse(mModel.get(CONTAINER_WRAPS_TILES));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.NTP_AURORA_V2 + ":layout_type/" + LayoutType.REMOVE})
    public void testContainerWrapsTiles_RemoveComposeplate() {
        createMediator(/* isLff= */ true);
        Assert.assertFalse(mModel.get(CONTAINER_WRAPS_TILES));

        createMediator(/* isLff= */ false);
        Assert.assertFalse(mModel.get(CONTAINER_WRAPS_TILES));
    }

    private void createMediator() {
        createMediator(/* isLff= */ false);
    }

    private void createMediator(boolean isLff) {
        LayoutInflater inflater = LayoutInflater.from(mContext);
        mMvTilesContainerLayout =
                (ViewGroup) inflater.inflate(R.layout.mv_tiles_layout, /* root= */ null);
        mMvTilesLayout = mMvTilesContainerLayout.findViewById(R.id.mv_tiles_layout);
        mTileView =
                (SuggestionsTileView)
                        inflater.inflate(
                                R.layout.suggestions_tile_view,
                                mMvTilesLayout,
                                /* attachToRoot= */ false);
        mTileView.initialize(mTile, /* titleLines= */ 1);
        mMvTilesLayout.addTile(mTileView);

        mMediator =
                new MostVisitedTilesMediator(
                        mContext,
                        mUiConfig,
                        mMvTilesContainerLayout,
                        mTileRenderer,
                        mModel,
                        isLff,
                        mSnapshotTileGridChangedRunnable,
                        mTileCountChangedRunnable);
        mMediator.initWithNative(
                mProfile,
                mUserEducationHelper,
                mSuggestionsUiDelegate,
                mContextMenuManager,
                mTileGroupDelegate,
                mOfflinePageBridge,
                mTileRenderer);
    }

    private void verifyLayoutParams(
            MarginLayoutParams marginLayoutParams, int expectedWidth, int expectedLateralMargin) {
        Assert.assertEquals(expectedWidth, marginLayoutParams.width);
        Assert.assertEquals(expectedLateralMargin, marginLayoutParams.leftMargin);
        Assert.assertEquals(expectedLateralMargin, marginLayoutParams.rightMargin);
    }
}
