// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp.search;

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

import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Point;
import android.graphics.Rect;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.text.TextWatcher;
import android.view.ContextThemeWrapper;
import android.view.LayoutInflater;
import android.view.View;
import android.view.View.OnClickListener;
import android.view.ViewGroup;
import android.widget.FrameLayout;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.composeplate.ComposeplateUtils;
import org.chromium.chrome.browser.composeplate.ComposeplateUtilsJni;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.feed.FeedSurfaceScrollDelegate;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.lens.LensController;
import org.chromium.chrome.browser.lens.LensEntryPoint;
import org.chromium.chrome.browser.lens.LensIntentParams;
import org.chromium.chrome.browser.lens.LensQueryParams;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.ntp.NewTabPageManager;
import org.chromium.chrome.browser.ntp.NewTabPageUtils;
import org.chromium.chrome.browser.omnibox.fusebox.ComposeboxQueryControllerBridge;
import org.chromium.chrome.browser.omnibox.fusebox.ComposeboxQueryControllerBridgeJni;
import org.chromium.chrome.browser.omnibox.status.StatusProperties.StatusIconResource;
import org.chromium.chrome.browser.page_load_metrics.ChromeNavigationInitiator;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.renderer_host.ChromeNavigationUiData;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.util.BrowserUiUtils;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.FeatureProperties;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.feature_engagement.UiFormat;
import org.chromium.components.omnibox.AutocompleteRequestType;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.components.omnibox.OmniboxFeatureList;
import org.chromium.components.omnibox.OmniboxFocusReason;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.search_engines.TemplateUrlService.TemplateUrlServiceObserver;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.test.util.MockitoHelper;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.List;
import java.util.function.Supplier;

/** Unit tests for {@link SearchBoxMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SearchBoxMediatorUnitTest {
    private static final String DEFAULT_HINT = "Default Hint";
    private static final FeatureProperties INLINE_PROMO_PROPERTIES =
            new FeatureProperties(UiFormat.INLINE_PROMO);
    private static final String NEW_HINT = "Search with New Engine";
    private static final String ENABLE_NTP_PLUS_BUTTON =
            OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT + ":show_ntp_plus_button/true";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private ActivityLifecycleDispatcher mActivityLifecycleDispatcher;
    @Mock private OnClickListener mLensClickListener;
    @Mock private OnClickListener mAiChipClickListener;
    @Mock private OnClickListener mVoiceSearchClickListener;
    @Mock private OnClickListener mSearchBoxClickListener;
    @Mock private View.OnDragListener mSearchBoxDragListener;
    @Mock private TextWatcher mSearchBoxTextWatcher;
    @Mock private FeedSurfaceScrollDelegate mScrollDelegate;
    @Mock private Supplier<Integer> mTabStripHeightSupplier;
    @Mock private NewTabPageManager mNewTabPageManager;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private LensController mLensController;
    @Mock private Profile mProfile;
    @Mock private ComposeplateUtils.Natives mComposeplateUtilsJni;
    @Mock private TemplateUrlService mTemplateUrlService;
    @Mock private ComposeboxQueryControllerBridge.Natives mComposeboxBridgeJni;
    @Mock private Tracker mTracker;
    @Captor private ArgumentCaptor<TemplateUrlServiceObserver> mTemplateUrlServiceObserverCaptor;
    @Captor private ArgumentCaptor<LoadUrlParams> mLoadUrlParamsCaptor;
    @Captor private ArgumentCaptor<Callback<Boolean>> mTrackerInitCallbackCaptor;

    private Context mContext;
    private SearchBoxContainerView mView;
    private View mSearchBoxView;
    private PropertyModel mPropertyModel;
    private SearchBoxMediator mMediator;

    @Before
    public void setup() {
        TrackerFactory.setTrackerForTests(mTracker);
        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        mView =
                (SearchBoxContainerView)
                        LayoutInflater.from(mContext)
                                .inflate(R.layout.fake_search_box_layout, null);
        mSearchBoxView = mView.mSearchBoxView;
        mPropertyModel = new PropertyModel.Builder(SearchBoxProperties.ALL_KEYS).build();
        LensController.setInstanceForTesting(mLensController);
        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);
        when(mTemplateUrlService.isDefaultSearchEngineGoogle()).thenReturn(true);

        ComposeplateUtilsJni.setInstanceForTesting(mComposeplateUtilsJni);
        when(mComposeplateUtilsJni.isAimEntrypointEligible(any())).thenReturn(false);
        ComposeboxQueryControllerBridgeJni.setInstanceForTesting(mComposeboxBridgeJni);
        when(mComposeboxBridgeJni.isFuseboxEligibleForProfile(any())).thenReturn(true);

        mMediator = createMediator(mPropertyModel, /* isLff= */ false);
        mMediator.setSearchBoxHintText(DEFAULT_HINT);
    }

    private SearchBoxMediator createMediator(PropertyModel model, boolean isLff) {
        return new SearchBoxMediator(
                mContext,
                model,
                mView,
                isLff,
                mActivityLifecycleDispatcher,
                mNewTabPageManager,
                /* isIncognito= */ false,
                mWindowAndroid,
                mProfile);
    }

    private void assertRestingUIState() {
        assertFalse(mMediator.isHintAnimatorActiveForTesting());
        assertEquals(1f, mPropertyModel.get(SearchBoxProperties.PLUS_BUTTON_ALPHA), 0.001f);
        assertEquals(0f, mPropertyModel.get(SearchBoxProperties.PLUS_BUTTON_ROTATION), 0.001f);
        assertEquals(1f, mPropertyModel.get(SearchBoxProperties.PLUS_BUTTON_SCALE), 0.001f);
        assertEquals(1f, mPropertyModel.get(SearchBoxProperties.HINT_TEXT_ALPHA), 0.001f);
        assertEquals(DEFAULT_HINT, mPropertyModel.get(SearchBoxProperties.SEARCH_BOX_HINT_TEXT));
        assertNotNull(mPropertyModel.get(SearchBoxProperties.PLUS_BUTTON_TINT));
    }

    private void stubInitializedTracker(boolean shouldTrigger) {
        MockitoHelper.doCallback((Callback<Boolean> callback) -> callback.onResult(true))
                .when(mTracker)
                .addOnInitializedCallback(any());
        when(mTracker.shouldTriggerHelpUi(
                        FeatureConstants.NTP_FUSEBOX_ANIMATION_FEATURE, INLINE_PROMO_PROPERTIES))
                .thenReturn(shouldTrigger);
    }

    private static HistogramWatcher createHintAnimationEventWatcher(
            boolean expectShown, boolean expectPlusButtonClicked) {
        HistogramWatcher.Builder builder = HistogramWatcher.newBuilder();
        if (expectShown) {
            builder.expectIntRecord(
                    SearchBoxMediator.HINT_ANIMATION_EVENT_HISTOGRAM,
                    SearchBoxMediator.HintAnimationEvent.SHOWN);
        }
        if (expectPlusButtonClicked) {
            builder.expectIntRecord(
                    SearchBoxMediator.HINT_ANIMATION_EVENT_HISTOGRAM,
                    SearchBoxMediator.HintAnimationEvent.PLUS_BUTTON_CLICKED);
        }
        if (!expectShown && !expectPlusButtonClicked) {
            builder.expectNoRecords(SearchBoxMediator.HINT_ANIMATION_EVENT_HISTOGRAM);
        }
        return builder.build();
    }

    @Test
    public void testOnDestroy() {
        verify(mTemplateUrlService).addObserver(mTemplateUrlServiceObserverCaptor.capture());
        TemplateUrlServiceObserver observer = mTemplateUrlServiceObserverCaptor.getValue();

        mPropertyModel.set(SearchBoxProperties.LENS_CLICK_CALLBACK, mLensClickListener);
        mPropertyModel.set(SearchBoxProperties.AI_CHIP_CLICK_CALLBACK, mAiChipClickListener);
        mPropertyModel.set(
                SearchBoxProperties.VOICE_SEARCH_CLICK_CALLBACK, mVoiceSearchClickListener);
        mPropertyModel.set(SearchBoxProperties.SEARCH_BOX_CLICK_CALLBACK, mSearchBoxClickListener);
        mPropertyModel.set(SearchBoxProperties.SEARCH_BOX_DRAG_CALLBACK, mSearchBoxDragListener);
        mPropertyModel.set(SearchBoxProperties.SEARCH_BOX_TEXT_WATCHER, mSearchBoxTextWatcher);
        mPropertyModel.set(SearchBoxProperties.DSE_ICON_DRAWABLE, new ColorDrawable(Color.RED));

        assertNotNull(mPropertyModel.get(SearchBoxProperties.LENS_CLICK_CALLBACK));
        assertNotNull(mPropertyModel.get(SearchBoxProperties.AI_CHIP_CLICK_CALLBACK));
        assertNotNull(mPropertyModel.get(SearchBoxProperties.VOICE_SEARCH_CLICK_CALLBACK));
        assertNotNull(mPropertyModel.get(SearchBoxProperties.SEARCH_BOX_CLICK_CALLBACK));
        assertNotNull(mPropertyModel.get(SearchBoxProperties.SEARCH_BOX_DRAG_CALLBACK));
        assertNotNull(mPropertyModel.get(SearchBoxProperties.SEARCH_BOX_TEXT_WATCHER));
        assertNotNull(mPropertyModel.get(SearchBoxProperties.DSE_ICON_DRAWABLE));

        mMediator.onDestroy();

        verify(mActivityLifecycleDispatcher).unregister(mMediator);
        verify(mTemplateUrlService).removeObserver(observer);
        assertNull(mPropertyModel.get(SearchBoxProperties.LENS_CLICK_CALLBACK));
        assertNull(mPropertyModel.get(SearchBoxProperties.AI_CHIP_CLICK_CALLBACK));
        assertNull(mPropertyModel.get(SearchBoxProperties.VOICE_SEARCH_CLICK_CALLBACK));
        assertNull(mPropertyModel.get(SearchBoxProperties.SEARCH_BOX_CLICK_CALLBACK));
        assertNull(mPropertyModel.get(SearchBoxProperties.SEARCH_BOX_DRAG_CALLBACK));
        assertNull(mPropertyModel.get(SearchBoxProperties.SEARCH_BOX_TEXT_WATCHER));
        assertNull(mPropertyModel.get(SearchBoxProperties.DSE_ICON_DRAWABLE));
    }

    @Test
    public void testSetSearchEngineIcon() {
        Drawable drawable = new ColorDrawable(Color.RED);
        StatusIconResource newIcon = new StatusIconResource(drawable);
        mMediator.setSearchEngineIcon(newIcon);
        assertEquals(drawable, mPropertyModel.get(SearchBoxProperties.DSE_ICON_DRAWABLE));
    }

    @Test
    public void testSetSearchEngineIcon_Google() {
        StatusIconResource googleIcon = new StatusIconResource(R.drawable.ic_logo_googleg_20dp, 0);
        mMediator.setSearchEngineIcon(googleIcon);
        assertNotNull(mPropertyModel.get(SearchBoxProperties.DSE_ICON_DRAWABLE));
        assertNull(mPropertyModel.get(SearchBoxProperties.DSE_ICON_TINT));
        assertEquals(
                R.drawable.ic_logo_googleg_24dp,
                shadowOf(mPropertyModel.get(SearchBoxProperties.DSE_ICON_DRAWABLE))
                        .getCreatedFromResId());
    }

    @Test
    public void testSetSearchEngineIcon_Null() {
        mMediator.setSearchEngineIcon(null);
        assertNotNull(mPropertyModel.get(SearchBoxProperties.DSE_ICON_DRAWABLE));
        assertNotNull(mPropertyModel.get(SearchBoxProperties.DSE_ICON_TINT));
        assertEquals(
                R.drawable.ic_search_24dp,
                shadowOf(mPropertyModel.get(SearchBoxProperties.DSE_ICON_DRAWABLE))
                        .getCreatedFromResId());
    }

    @Test
    public void testSetSearchEngineIcon_onDesktop() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        StatusIconResource googleIcon = new StatusIconResource(R.drawable.ic_logo_googleg_20dp, 0);
        mMediator.setSearchEngineIcon(googleIcon);
        assertNotNull(mPropertyModel.get(SearchBoxProperties.DSE_ICON_DRAWABLE));
        assertNotNull(mPropertyModel.get(SearchBoxProperties.DSE_ICON_TINT));
        assertEquals(
                R.drawable.ic_search_24dp,
                shadowOf(mPropertyModel.get(SearchBoxProperties.DSE_ICON_DRAWABLE))
                        .getCreatedFromResId());
    }

    @Test
    public void testSetSearchEngineIcon_NonGoogle_onDesktop() {
        when(mTemplateUrlService.isDefaultSearchEngineGoogle()).thenReturn(false);
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        Drawable drawable = new ColorDrawable(Color.RED);
        StatusIconResource newIcon = new StatusIconResource(drawable);
        mMediator.setSearchEngineIcon(newIcon);
        assertEquals(drawable, mPropertyModel.get(SearchBoxProperties.DSE_ICON_DRAWABLE));
        assertNull(mPropertyModel.get(SearchBoxProperties.DSE_ICON_TINT));
    }

    @Test
    @EnableFeatures(ENABLE_NTP_PLUS_BUTTON)
    public void testUpdateStartIcon_AllConditionsMet() {
        verify(mTemplateUrlService).addObserver(mTemplateUrlServiceObserverCaptor.capture());
        mTemplateUrlServiceObserverCaptor.getValue().onTemplateURLServiceChanged();

        assertTrue(mPropertyModel.get(SearchBoxProperties.PLUS_BUTTON_VISIBILITY));
    }

    @Test
    @EnableFeatures(ENABLE_NTP_PLUS_BUTTON)
    public void testUpdateStartIcon_PolicyDisabled() {
        when(mComposeboxBridgeJni.isFuseboxEligibleForProfile(any())).thenReturn(false);
        verify(mTemplateUrlService).addObserver(mTemplateUrlServiceObserverCaptor.capture());
        mTemplateUrlServiceObserverCaptor.getValue().onTemplateURLServiceChanged();

        assertFalse(mPropertyModel.get(SearchBoxProperties.PLUS_BUTTON_VISIBILITY));
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT + ":show_ntp_plus_button/false")
    public void testUpdateStartIcon_ParamDisabled() {
        ComposeplateUtils.setIsEnabledForTesting(true);
        assertFalse(mPropertyModel.get(SearchBoxProperties.PLUS_BUTTON_VISIBILITY));
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testUpdateStartIcon_NotEligible() {
        when(mComposeboxBridgeJni.isFuseboxEligibleForProfile(any())).thenReturn(false);
        verify(mTemplateUrlService).addObserver(mTemplateUrlServiceObserverCaptor.capture());
        mTemplateUrlServiceObserverCaptor.getValue().onTemplateURLServiceChanged();

        assertFalse(mPropertyModel.get(SearchBoxProperties.PLUS_BUTTON_VISIBILITY));
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testUpdateStartIcon_NotGoogle() {
        when(mTemplateUrlService.isDefaultSearchEngineGoogle()).thenReturn(false);

        verify(mTemplateUrlService).addObserver(mTemplateUrlServiceObserverCaptor.capture());
        mTemplateUrlServiceObserverCaptor.getValue().onTemplateURLServiceChanged();

        assertFalse(mPropertyModel.get(SearchBoxProperties.PLUS_BUTTON_VISIBILITY));
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testUpdateStartIcon_FeatureDisabled() {
        verify(mTemplateUrlService).addObserver(mTemplateUrlServiceObserverCaptor.capture());
        mTemplateUrlServiceObserverCaptor.getValue().onTemplateURLServiceChanged();

        assertFalse(mPropertyModel.get(SearchBoxProperties.PLUS_BUTTON_VISIBILITY));
    }

    @Test
    public void testSetEndPadding() {
        int padding = 10;
        mMediator.setEndPadding(padding);
        assertEquals(padding, mPropertyModel.get(SearchBoxProperties.SEARCH_BOX_END_PADDING));
    }

    @Test
    public void testSetSearchBoxTextAppearance() {
        int resId = R.style.TextAppearance_FakeSearchBoxTextMedium;
        mMediator.setSearchBoxTextAppearance(resId);
        assertEquals(resId, mPropertyModel.get(SearchBoxProperties.SEARCH_BOX_TEXT_STYLE_RES_ID));
    }

    @Test
    public void testEnableSearchBoxEditText() {
        mMediator.enableSearchBoxEditText(true);
        assertTrue(mPropertyModel.get(SearchBoxProperties.ENABLE_SEARCH_BOX_EDIT_TEXT));

        mMediator.enableSearchBoxEditText(false);
        assertFalse(mPropertyModel.get(SearchBoxProperties.ENABLE_SEARCH_BOX_EDIT_TEXT));
    }

    @Test
    public void testSetSearchBoxHintText() {
        String hint = "new hint";
        mMediator.setSearchBoxHintText(hint);
        assertEquals(hint, mPropertyModel.get(SearchBoxProperties.SEARCH_BOX_HINT_TEXT));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.NTP_AURORA)
    public void testApplyWhiteBackgroundWithShadow() {
        Drawable defaultBackground =
                mContext.getDrawable(R.drawable.home_surface_search_box_background);

        // Tests the case to apply a white background with shadow.
        int resId = R.style.TextAppearance_FakeSearchBoxTextMediumDark;
        ColorStateList colorStateList =
                ComposeplateUtils.getSearchBoxIconColorTint(
                        mContext, /* shouldApplyWhiteBackgroundOnSearchBox= */ true);
        mMediator.applyWhiteBackground(true);
        assertTrue(mPropertyModel.get(SearchBoxProperties.APPLY_WHITE_BACKGROUND_AND_SHADOW));
        assertEquals(resId, mPropertyModel.get(SearchBoxProperties.SEARCH_BOX_TEXT_STYLE_RES_ID));
        assertEquals(
                colorStateList,
                mPropertyModel.get(SearchBoxProperties.VOICE_SEARCH_COLOR_STATE_LIST));
        assertEquals(colorStateList, mPropertyModel.get(SearchBoxProperties.PLUS_BUTTON_TINT));
        assertEquals(colorStateList, mPropertyModel.get(SearchBoxProperties.DSE_ICON_TINT));
        verifyApplyBackground(mSearchBoxView);

        // Tests the case to remove the white background with shadow.
        resId = R.style.TextAppearance_FakeSearchBoxTextMedium;
        colorStateList =
                ComposeplateUtils.getSearchBoxIconColorTint(
                        mContext, /* shouldApplyWhiteBackgroundOnSearchBox= */ false);
        mMediator.applyWhiteBackground(false);
        assertFalse(mPropertyModel.get(SearchBoxProperties.APPLY_WHITE_BACKGROUND_AND_SHADOW));
        assertEquals(resId, mPropertyModel.get(SearchBoxProperties.SEARCH_BOX_TEXT_STYLE_RES_ID));
        assertEquals(
                colorStateList,
                mPropertyModel.get(SearchBoxProperties.VOICE_SEARCH_COLOR_STATE_LIST));
        assertEquals(colorStateList, mPropertyModel.get(SearchBoxProperties.PLUS_BUTTON_TINT));
        assertEquals(colorStateList, mPropertyModel.get(SearchBoxProperties.DSE_ICON_TINT));
        verifyResetBackground(mSearchBoxView, defaultBackground);
    }

    @Test
    public void testIsSearchBoxOffscreen() {
        // Mock scroll view not initialized.
        when(mScrollDelegate.isScrollViewInitialized()).thenReturn(false);
        assertFalse(mMediator.isSearchBoxOffscreen(mScrollDelegate));

        // Mock scroll view initialized.
        when(mScrollDelegate.isScrollViewInitialized()).thenReturn(true);

        // Mock first child not visible.
        when(mScrollDelegate.isChildVisibleAtPosition(0)).thenReturn(false);
        assertTrue(mMediator.isSearchBoxOffscreen(mScrollDelegate));

        // Mock first child visible, but scroll offset is large.
        when(mScrollDelegate.isChildVisibleAtPosition(0)).thenReturn(true);
        int searchBoxTop = 100;
        mView.setTop(searchBoxTop);
        int transitionEndOffset =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.ntp_search_box_transition_end_offset);
        int scrollY = searchBoxTop + transitionEndOffset + 1;
        when(mScrollDelegate.getVerticalScrollOffset()).thenReturn(scrollY);
        assertTrue(mMediator.isSearchBoxOffscreen(mScrollDelegate));

        // Mock first child visible, scroll offset is small.
        scrollY = searchBoxTop + transitionEndOffset;
        when(mScrollDelegate.getVerticalScrollOffset()).thenReturn(scrollY);
        assertFalse(mMediator.isSearchBoxOffscreen(mScrollDelegate));
    }

    @Test
    public void testGetToolbarTransitionPercentage_NotInitialized() {
        // Sets the scroll delegate hasn't been initialized.
        when(mScrollDelegate.isScrollViewInitialized()).thenReturn(false);
        int transitionStartOffset = 30;
        float expectedPercentage = 0f;
        assertEquals(
                expectedPercentage,
                mMediator.getToolbarTransitionPercentage(
                        mScrollDelegate, mTabStripHeightSupplier, transitionStartOffset),
                0.01f);

        // When the view isn't fully initialized at startup, mView.getTop() returns 0.
        mView.setTop(0);
        when(mScrollDelegate.isScrollViewInitialized()).thenReturn(true);
        when(mScrollDelegate.isChildVisibleAtPosition(0)).thenReturn(true);
        when(mScrollDelegate.getVerticalScrollOffset()).thenReturn(0);

        assertEquals(
                expectedPercentage,
                mMediator.getToolbarTransitionPercentage(
                        mScrollDelegate, mTabStripHeightSupplier, transitionStartOffset),
                0.01f);
    }

    @Test
    public void testGetToolbarTransitionPercentage_Offscreen() {
        when(mScrollDelegate.isScrollViewInitialized()).thenReturn(true);
        when(mScrollDelegate.isChildVisibleAtPosition(0)).thenReturn(false);
        int transitionStartOffset = 30;

        float expectedPercentage = 1f;
        assertEquals(
                expectedPercentage,
                mMediator.getToolbarTransitionPercentage(
                        mScrollDelegate, mTabStripHeightSupplier, transitionStartOffset),
                0.01f);
    }

    @Test
    public void testGetToolbarTransitionPercentage() {
        int searchBoxTop = 100;
        int searchBoxPaddingTop = 10;
        int transitionStartOffset = 50;
        int tabStripHeight = 30;
        int transitionEndOffset =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.ntp_search_box_transition_end_offset);
        mView.setTop(searchBoxTop);
        mView.setPadding(0, searchBoxPaddingTop, 0, 0);

        when(mScrollDelegate.isScrollViewInitialized()).thenReturn(true);
        when(mScrollDelegate.isChildVisibleAtPosition(0)).thenReturn(true);
        when(mTabStripHeightSupplier.get()).thenReturn(tabStripHeight);

        // Transition starts when scrollY = searchBoxTop + paddingTop - transitionStartOffset -
        // tabStripHeight.
        int scrollY = (searchBoxTop + searchBoxPaddingTop) - transitionStartOffset - tabStripHeight;
        when(mScrollDelegate.getVerticalScrollOffset()).thenReturn(scrollY);
        float expectedPercentage = 0f;
        assertEquals(
                expectedPercentage,
                mMediator.getToolbarTransitionPercentage(
                        mScrollDelegate, mTabStripHeightSupplier, transitionStartOffset),
                0.01f);

        // Transition ends when scrollY = searchBoxTop + paddingTop + transitionEndOffset -
        // tabStripHeight.
        scrollY = searchBoxTop + searchBoxPaddingTop + transitionEndOffset - tabStripHeight;
        when(mScrollDelegate.getVerticalScrollOffset()).thenReturn(scrollY);
        expectedPercentage = 1f;
        assertEquals(
                expectedPercentage,
                mMediator.getToolbarTransitionPercentage(
                        mScrollDelegate, mTabStripHeightSupplier, transitionStartOffset),
                0.01f);

        // Transition in the middle.
        scrollY =
                searchBoxTop
                        + searchBoxPaddingTop
                        + transitionEndOffset
                        - tabStripHeight
                        - (transitionStartOffset + transitionEndOffset) / 2;
        when(mScrollDelegate.getVerticalScrollOffset()).thenReturn(scrollY);
        expectedPercentage = 0.5f;
        assertEquals(
                expectedPercentage,
                mMediator.getToolbarTransitionPercentage(
                        mScrollDelegate, mTabStripHeightSupplier, transitionStartOffset),
                0.01f);
    }

    @Test
    public void testGetToolbarTransitionPercentage_Tablet() {
        SearchBoxMediator tabletMediator = createMediator(mPropertyModel, /* isLff= */ true);
        int searchBoxTop = 100;
        int searchBoxPaddingTop = 10;
        int transitionStartOffset = 50;
        int tabStripHeight = 30;
        mView.setTop(searchBoxTop);
        mView.setPadding(0, searchBoxPaddingTop, 0, 0);

        when(mScrollDelegate.isScrollViewInitialized()).thenReturn(true);
        when(mScrollDelegate.isChildVisibleAtPosition(0)).thenReturn(true);
        when(mTabStripHeightSupplier.get()).thenReturn(tabStripHeight);

        // Transition starts when scrollY = searchBoxTop + paddingTop - transitionStartOffset -
        // tabStripHeight.
        int scrollY = (searchBoxTop + searchBoxPaddingTop) - transitionStartOffset - tabStripHeight;
        when(mScrollDelegate.getVerticalScrollOffset()).thenReturn(scrollY);
        float expectedPercentage = 0f;
        assertEquals(
                expectedPercentage,
                tabletMediator.getToolbarTransitionPercentage(
                        mScrollDelegate, mTabStripHeightSupplier, transitionStartOffset),
                0.01f);

        // On tablet transitionEndOffset is 0.
        // Transition ends when scrollY = searchBoxTop + paddingTop - tabStripHeight.
        scrollY = searchBoxTop + searchBoxPaddingTop - tabStripHeight;
        when(mScrollDelegate.getVerticalScrollOffset()).thenReturn(scrollY);
        expectedPercentage = 1f;
        assertEquals(
                expectedPercentage,
                tabletMediator.getToolbarTransitionPercentage(
                        mScrollDelegate, mTabStripHeightSupplier, transitionStartOffset),
                0.01f);
    }

    @Test
    public void testGetSearchBoxBounds() {
        Rect bounds = new Rect();
        Point translation = new Point();
        int verticalInset = 5;

        int searchBoxLeft = 10;
        int searchBoxTop = 20;
        int searchBoxWidth = 100;
        int searchBoxHeight = 40;
        mView.setLeft(searchBoxLeft);
        mView.setTop(searchBoxTop);
        mView.setRight(searchBoxLeft + searchBoxWidth);
        mView.setBottom(searchBoxTop + searchBoxHeight);

        ViewGroup parentView = new FrameLayout(mContext);
        ViewGroup rootView = new FrameLayout(mContext);
        rootView.addView(parentView);
        parentView.addView(mView);

        int parentX = 5;
        int parentY = 10;
        parentView.setX(parentX);
        parentView.setY(parentY);
        parentView.setScrollX(0);
        parentView.setScrollY(0);

        rootView.setScrollX(0);
        rootView.setScrollY(0);

        when(mScrollDelegate.isScrollViewInitialized()).thenReturn(true);
        when(mScrollDelegate.isChildVisibleAtPosition(0)).thenReturn(true);
        // Ensure scrollY is not large enough to trigger offscreen.
        when(mScrollDelegate.getVerticalScrollOffset()).thenReturn(0);

        mMediator.getSearchBoxBounds(bounds, translation, rootView, mScrollDelegate, verticalInset);

        int expectedTranslationX = parentX;
        int expectedTranslationY = parentY;
        assertEquals(new Point(expectedTranslationX, expectedTranslationY), translation);

        Rect expectedBounds =
                new Rect(
                        searchBoxLeft + expectedTranslationX,
                        searchBoxTop + expectedTranslationY,
                        searchBoxLeft + searchBoxWidth + expectedTranslationX,
                        searchBoxTop + searchBoxHeight + expectedTranslationY);
        expectedBounds.inset(0, verticalInset);
        assertEquals(expectedBounds, bounds);
    }

    @Test
    public void testOnSearchBoxClick() {
        OnClickListener listener =
                mPropertyModel.get(SearchBoxProperties.SEARCH_BOX_CLICK_CALLBACK);
        assertNotNull(listener);
        listener.onClick(mView);
        verify(mNewTabPageManager)
                .focusSearchBox(
                        false,
                        AutocompleteRequestType.SEARCH,
                        OmniboxFocusReason.FAKE_BOX_TAP,
                        null);
    }

    @Test
    public void testOnVoiceSearchClick() {
        OnClickListener listener =
                mPropertyModel.get(SearchBoxProperties.VOICE_SEARCH_CLICK_CALLBACK);
        assertNotNull(listener);
        listener.onClick(mView);
        verify(mNewTabPageManager)
                .focusSearchBox(
                        true,
                        AutocompleteRequestType.SEARCH,
                        OmniboxFocusReason.FAKE_BOX_TAP,
                        null);
    }

    @Test
    public void testOnPlusButtonClick() {
        OnClickListener listener =
                mPropertyModel.get(SearchBoxProperties.PLUS_BUTTON_CLICK_CALLBACK);
        assertNotNull(listener);
        listener.onClick(mView);
        verify(mNewTabPageManager)
                .focusSearchBox(
                        false,
                        AutocompleteRequestType.SEARCH,
                        OmniboxFocusReason.FAKE_BOX_PLUS_BUTTON_TAP,
                        null);
    }

    @Test
    public void testOnLensClick() {
        UserActionTester userActionTester = new UserActionTester();
        OnClickListener listener = mPropertyModel.get(SearchBoxProperties.LENS_CLICK_CALLBACK);
        assertNotNull(listener);
        listener.onClick(mView);
        verify(mLensController).startLens(eq(mWindowAndroid), any(LensIntentParams.class));
        assertTrue(userActionTester.getActions().contains("NewTabPage.SearchBox.Lens"));
        userActionTester.tearDown();
    }

    @Test
    public void testUpdateAiChip_Show() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        ComposeplateUtils.setIsEnabledForTesting(true);

        verify(mTemplateUrlService).addObserver(mTemplateUrlServiceObserverCaptor.capture());
        TemplateUrlServiceObserver observer = mTemplateUrlServiceObserverCaptor.getValue();

        observer.onTemplateURLServiceChanged();

        assertTrue(mPropertyModel.get(SearchBoxProperties.AI_CHIP_VISIBILITY));
    }

    @Test
    public void testUpdateAiChip_Hide_NonDesktop() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        ComposeplateUtils.setIsEnabledForTesting(true);

        verify(mTemplateUrlService).addObserver(mTemplateUrlServiceObserverCaptor.capture());
        TemplateUrlServiceObserver observer = mTemplateUrlServiceObserverCaptor.getValue();

        observer.onTemplateURLServiceChanged();

        assertFalse(mPropertyModel.get(SearchBoxProperties.AI_CHIP_VISIBILITY));
    }

    @Test
    public void testUpdateAiChip_Hide_ComposeplateDisabled() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        ComposeplateUtils.setIsEnabledForTesting(false);

        verify(mTemplateUrlService).addObserver(mTemplateUrlServiceObserverCaptor.capture());
        TemplateUrlServiceObserver observer = mTemplateUrlServiceObserverCaptor.getValue();

        observer.onTemplateURLServiceChanged();

        assertFalse(mPropertyModel.get(SearchBoxProperties.AI_CHIP_VISIBILITY));
    }

    @Test
    public void testOnAiChipClick() {
        GURL mockUrl = new GURL("https://google.com/ai");
        when(mTemplateUrlService.getComposeplateUrl()).thenReturn(mockUrl);

        OnClickListener listener = mPropertyModel.get(SearchBoxProperties.AI_CHIP_CLICK_CALLBACK);
        assertNotNull(listener);

        listener.onClick(mView);

        verify(mNewTabPageManager).loadUrl(mLoadUrlParamsCaptor.capture(), eq(false));
        LoadUrlParams params = mLoadUrlParamsCaptor.getValue();
        assertEquals(mockUrl.getSpec(), params.getUrl());
        assertTrue(params.getNavigationUIDataSupplier() instanceof ChromeNavigationUiData);
        ChromeNavigationUiData uiData =
                (ChromeNavigationUiData) params.getNavigationUIDataSupplier();
        assertEquals(
                Integer.valueOf(ChromeNavigationInitiator.NEW_TAB_PAGE_AI_MODE),
                uiData.getNavigationInitiatorForTesting());
    }

    private void verifyApplyBackground(View view) {
        View searchBoxShadowContainer = view.findViewById(R.id.search_box_shadow_container);
        Drawable whiteBackground = searchBoxShadowContainer.getBackground();
        if (NewTabPageUtils.isNtpAuroraEnabled()) {
            assertEquals(
                    R.drawable.fake_search_box_white_with_primary_color_alpha_2,
                    shadowOf(whiteBackground).getCreatedFromResId());
        } else {
            // Verifies that the background is set to color white.
            assertTrue(whiteBackground instanceof GradientDrawable);
            assertEquals(
                    Color.WHITE, ((GradientDrawable) whiteBackground).getColor().getDefaultColor());
        }
    }

    private void verifyResetBackground(View view, Drawable defaultBackground) {
        View searchBoxShadowContainer = view.findViewById(R.id.search_box_shadow_container);
        if (NewTabPageUtils.isNtpAuroraEnabled()) {
            assertEquals(
                    R.drawable.fake_search_box_background,
                    shadowOf(searchBoxShadowContainer.getBackground()).getCreatedFromResId());
        } else {
            // Verifies that the background of the view is to reset.
            assertEquals(
                    ((GradientDrawable) defaultBackground).getColor().getDefaultColor(),
                    ((GradientDrawable) searchBoxShadowContainer.getBackground())
                            .getColor()
                            .getDefaultColor());
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NTP_AURORA)
    public void testGetFakeSearchBoxTextStyle_auroraEnabled_applyTrue() {
        assertEquals(
                R.style.TextAppearance_FakeSearchBoxTextNewStyleDark,
                mMediator.getFakeSearchBoxTextStyle(/* apply= */ true));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NTP_AURORA)
    public void testGetFakeSearchBoxTextStyle_auroraEnabled_applyFalse() {
        assertEquals(
                R.style.TextAppearance_FakeSearchBoxTextNewStyle,
                mMediator.getFakeSearchBoxTextStyle(/* apply= */ false));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.NTP_AURORA)
    public void testGetFakeSearchBoxTextStyle_auroraDisabled_applyTrue() {
        assertEquals(
                R.style.TextAppearance_FakeSearchBoxTextMediumDark,
                mMediator.getFakeSearchBoxTextStyle(/* apply= */ true));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.NTP_AURORA)
    public void testGetFakeSearchBoxTextStyle_auroraDisabled_applyFalse() {
        assertEquals(
                R.style.TextAppearance_FakeSearchBoxTextMedium,
                mMediator.getFakeSearchBoxTextStyle(/* apply= */ false));
    }

    @Test
    public void testIsLensEnabled_suppressedWhenAndroidAutoProjected() {
        when(mLensController.isLensEnabled(any())).thenReturn(true);
        BrowserUiUtils.setIsAndroidAutoProjectedForTesting(false);
        assertTrue(
                mMediator.isLensEnabled(
                        LensEntryPoint.NEW_TAB_PAGE, /* isIncognito= */ false, /* isLff= */ false));
        ArgumentCaptor<LensQueryParams> paramsCaptor =
                ArgumentCaptor.forClass(LensQueryParams.class);
        verify(mLensController).isLensEnabled(paramsCaptor.capture());
        assertEquals(mTemplateUrlService, paramsCaptor.getValue().getTemplateUrlService());

        BrowserUiUtils.setIsAndroidAutoProjectedForTesting(true);
        assertFalse(
                mMediator.isLensEnabled(
                        LensEntryPoint.NEW_TAB_PAGE, /* isIncognito= */ false, /* isLff= */ false));
    }

    @Test
    @EnableFeatures(ENABLE_NTP_PLUS_BUTTON)
    public void testHintAnimation_triggersWhenTrackerAllows() {
        stubInitializedTracker(true);

        mMediator.maybeStartHintAnimation();

        assertTrue(mMediator.isHintAnimatorActiveForTesting());
        verify(mTracker)
                .shouldTriggerHelpUi(
                        FeatureConstants.NTP_FUSEBOX_ANIMATION_FEATURE, INLINE_PROMO_PROPERTIES);
        verify(mTracker, never()).dismissed(FeatureConstants.NTP_FUSEBOX_ANIMATION_FEATURE);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTracker).dismissed(FeatureConstants.NTP_FUSEBOX_ANIMATION_FEATURE);
        assertRestingUIState();
    }

    @Test
    @EnableFeatures(ENABLE_NTP_PLUS_BUTTON)
    public void testHintAnimation_notRestartedWhenAlreadyActive() {
        stubInitializedTracker(true);

        mMediator.maybeStartHintAnimation();
        mMediator.maybeStartHintAnimation();

        assertTrue(mMediator.isHintAnimatorActiveForTesting());
        verify(mTracker)
                .shouldTriggerHelpUi(
                        FeatureConstants.NTP_FUSEBOX_ANIMATION_FEATURE, INLINE_PROMO_PROPERTIES);
    }

    @Test
    @EnableFeatures(ENABLE_NTP_PLUS_BUTTON)
    public void testHintAnimation_notStartedWhenTrackerDenies() {
        stubInitializedTracker(false);

        mMediator.maybeStartHintAnimation();

        assertFalse(mMediator.isHintAnimatorActiveForTesting());
        verify(mTracker)
                .shouldTriggerHelpUi(
                        FeatureConstants.NTP_FUSEBOX_ANIMATION_FEATURE, INLINE_PROMO_PROPERTIES);
        verify(mTracker, never()).dismissed(FeatureConstants.NTP_FUSEBOX_ANIMATION_FEATURE);
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testHintAnimation_noFetWhenPlusButtonHidden() {
        mMediator.maybeStartHintAnimation();

        assertFalse(mMediator.isHintAnimatorActiveForTesting());
        verify(mTracker, never()).addOnInitializedCallback(any());
        verify(mTracker, never())
                .shouldTriggerHelpUi(
                        FeatureConstants.NTP_FUSEBOX_ANIMATION_FEATURE, INLINE_PROMO_PROPERTIES);
    }

    @Test
    @EnableFeatures(ENABLE_NTP_PLUS_BUTTON)
    public void testHintAnimation_noFetOnDesktop() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);

        mMediator.maybeStartHintAnimation();

        assertFalse(mMediator.isHintAnimatorActiveForTesting());
        verify(mTracker, never()).addOnInitializedCallback(any());
        verify(mTracker, never())
                .shouldTriggerHelpUi(
                        FeatureConstants.NTP_FUSEBOX_ANIMATION_FEATURE, INLINE_PROMO_PROPERTIES);
    }

    @Test
    @EnableFeatures(ENABLE_NTP_PLUS_BUTTON)
    public void testHintAnimation_noFetWhenAnimatorsDisabled() {
        SearchBoxMediator.setAreAnimatorsEnabledForTesting(() -> false);

        mMediator.maybeStartHintAnimation();

        assertFalse(mMediator.isHintAnimatorActiveForTesting());
        verify(mTracker, never()).addOnInitializedCallback(any());
        verify(mTracker, never())
                .shouldTriggerHelpUi(
                        FeatureConstants.NTP_FUSEBOX_ANIMATION_FEATURE, INLINE_PROMO_PROPERTIES);
    }

    @Test
    @EnableFeatures(ENABLE_NTP_PLUS_BUTTON)
    public void testHintAnimation_noFetAfterDestroyed() {
        mMediator.onDestroy();

        mMediator.maybeStartHintAnimation();

        assertFalse(mMediator.isHintAnimatorActiveForTesting());
        verify(mTracker, never()).addOnInitializedCallback(any());
        verify(mTracker, never())
                .shouldTriggerHelpUi(
                        FeatureConstants.NTP_FUSEBOX_ANIMATION_FEATURE, INLINE_PROMO_PROPERTIES);
    }

    @Test
    @EnableFeatures(ENABLE_NTP_PLUS_BUTTON)
    public void testHintAnimation_noFetWhenTrackerInitFails() {
        mMediator.maybeStartHintAnimation();

        verify(mTracker).addOnInitializedCallback(mTrackerInitCallbackCaptor.capture());

        mTrackerInitCallbackCaptor.getValue().onResult(false);

        assertFalse(mMediator.isHintAnimatorActiveForTesting());
        verify(mTracker, never())
                .shouldTriggerHelpUi(
                        FeatureConstants.NTP_FUSEBOX_ANIMATION_FEATURE, INLINE_PROMO_PROPERTIES);
    }

    @Test
    @EnableFeatures(ENABLE_NTP_PLUS_BUTTON)
    public void testHintAnimation_noFetWhenDestroyedDuringInit() {
        mMediator.maybeStartHintAnimation();

        verify(mTracker).addOnInitializedCallback(mTrackerInitCallbackCaptor.capture());

        mMediator.onDestroy();
        mTrackerInitCallbackCaptor.getValue().onResult(true);

        assertFalse(mMediator.isHintAnimatorActiveForTesting());
        verify(mTracker, never())
                .shouldTriggerHelpUi(
                        FeatureConstants.NTP_FUSEBOX_ANIMATION_FEATURE, INLINE_PROMO_PROPERTIES);
    }

    @Test
    @EnableFeatures(ENABLE_NTP_PLUS_BUTTON)
    public void testHintAnimation_noFetWhenPlusButtonHiddenDuringInit() {
        mMediator.maybeStartHintAnimation();

        verify(mTracker).addOnInitializedCallback(mTrackerInitCallbackCaptor.capture());

        mPropertyModel.set(SearchBoxProperties.PLUS_BUTTON_VISIBILITY, false);
        mTrackerInitCallbackCaptor.getValue().onResult(true);

        assertFalse(mMediator.isHintAnimatorActiveForTesting());
        verify(mTracker, never())
                .shouldTriggerHelpUi(
                        FeatureConstants.NTP_FUSEBOX_ANIMATION_FEATURE, INLINE_PROMO_PROPERTIES);
    }

    @Test
    @EnableFeatures(ENABLE_NTP_PLUS_BUTTON)
    public void testHintAnimation_cancelledOnDestroy() {
        stubInitializedTracker(true);

        mMediator.maybeStartHintAnimation();

        assertTrue(mMediator.isHintAnimatorActiveForTesting());

        mMediator.onDestroy();

        assertFalse(mMediator.isHintAnimatorActiveForTesting());
        verify(mTracker)
                .shouldTriggerHelpUi(
                        FeatureConstants.NTP_FUSEBOX_ANIMATION_FEATURE, INLINE_PROMO_PROPERTIES);
        verify(mTracker).dismissed(FeatureConstants.NTP_FUSEBOX_ANIMATION_FEATURE);
        assertRestingUIState();
    }

    @Test
    @EnableFeatures(ENABLE_NTP_PLUS_BUTTON)
    public void testHintAnimation_cancelledOnDseChange() {
        stubInitializedTracker(true);

        mMediator.maybeStartHintAnimation();

        assertTrue(mMediator.isHintAnimatorActiveForTesting());
        verify(mTemplateUrlService).addObserver(mTemplateUrlServiceObserverCaptor.capture());

        mTemplateUrlServiceObserverCaptor.getValue().onTemplateURLServiceChanged();

        assertFalse(mMediator.isHintAnimatorActiveForTesting());
    }

    @Test
    @EnableFeatures(ENABLE_NTP_PLUS_BUTTON)
    public void testHintAnimation_cancelledOnApplyWhiteBackground() {
        stubInitializedTracker(true);
        mMediator.applyWhiteBackground(false);

        mMediator.maybeStartHintAnimation();

        assertTrue(mMediator.isHintAnimatorActiveForTesting());

        mMediator.applyWhiteBackground(true);

        assertFalse(mMediator.isHintAnimatorActiveForTesting());
        assertEquals(
                ComposeplateUtils.getSearchBoxIconColorTint(
                        mContext, /* shouldApplyWhiteBackgroundOnSearchBox= */ true),
                mPropertyModel.get(SearchBoxProperties.PLUS_BUTTON_TINT));
    }

    @Test
    @EnableFeatures(ENABLE_NTP_PLUS_BUTTON)
    public void testHintAnimation_cancelledOnSetSearchBoxHintText() {
        stubInitializedTracker(true);

        mMediator.maybeStartHintAnimation();

        assertTrue(mMediator.isHintAnimatorActiveForTesting());

        mMediator.setSearchBoxHintText(NEW_HINT);

        assertFalse(mMediator.isHintAnimatorActiveForTesting());
        assertEquals(NEW_HINT, mPropertyModel.get(SearchBoxProperties.SEARCH_BOX_HINT_TEXT));
    }

    @Test
    @EnableFeatures(ENABLE_NTP_PLUS_BUTTON)
    public void testHintAnimationEvent_shownWithoutClick_recordsShownOnly() {
        stubInitializedTracker(true);
        HistogramWatcher watcher =
                createHintAnimationEventWatcher(
                        /* expectShown= */ true, /* expectPlusButtonClicked= */ false);

        mMediator.maybeStartHintAnimation();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ENABLE_NTP_PLUS_BUTTON)
    public void testHintAnimationEvent_onPlusButtonClick_recordsShownAndPlusButtonClickedOnce() {
        stubInitializedTracker(true);
        HistogramWatcher watcher =
                createHintAnimationEventWatcher(
                        /* expectShown= */ true, /* expectPlusButtonClicked= */ true);
        OnClickListener listener =
                mPropertyModel.get(SearchBoxProperties.PLUS_BUTTON_CLICK_CALLBACK);

        mMediator.maybeStartHintAnimation();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        // Only the first plus button click should be recorded.
        listener.onClick(mView);
        listener.onClick(mView);

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ENABLE_NTP_PLUS_BUTTON)
    public void testHintAnimationEvent_cancelledDuringStartDelay_recordsNothing() {
        stubInitializedTracker(true);
        HistogramWatcher watcher =
                createHintAnimationEventWatcher(
                        /* expectShown= */ false, /* expectPlusButtonClicked= */ false);

        mMediator.maybeStartHintAnimation();
        mMediator.onDestroy();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ENABLE_NTP_PLUS_BUTTON)
    public void testHintAnimationEvent_notShown_recordsNothing() {
        HistogramWatcher watcher =
                createHintAnimationEventWatcher(
                        /* expectShown= */ false, /* expectPlusButtonClicked= */ false);
        OnClickListener listener =
                mPropertyModel.get(SearchBoxProperties.PLUS_BUTTON_CLICK_CALLBACK);

        // SearchBoxMediator#maybeStartHintAnimation() is not called.
        listener.onClick(mView);

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ENABLE_NTP_PLUS_BUTTON)
    public void testHintAnimationEvent_clickedBeforeShown_recordsShownOnly() {
        stubInitializedTracker(true);
        HistogramWatcher watcher =
                createHintAnimationEventWatcher(
                        /* expectShown= */ true, /* expectPlusButtonClicked= */ false);
        OnClickListener listener =
                mPropertyModel.get(SearchBoxProperties.PLUS_BUTTON_CLICK_CALLBACK);

        listener.onClick(mView);
        mMediator.maybeStartHintAnimation();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ENABLE_NTP_PLUS_BUTTON)
    public void testHintAnimationEvent_searchBoxFadedOut_recordsNothing() {
        stubInitializedTracker(true);
        mPropertyModel.set(SearchBoxProperties.ALPHA, 0f);
        HistogramWatcher watcher =
                createHintAnimationEventWatcher(
                        /* expectShown= */ false, /* expectPlusButtonClicked= */ false);

        mMediator.maybeStartHintAnimation();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ENABLE_NTP_PLUS_BUTTON)
    public void testHintAnimation_hintTextUnchangedByDefault() {
        stubInitializedTracker(true);
        List<String> observedHints = new ArrayList<>();
        mPropertyModel.addObserver(
                (source, propertyKey) -> {
                    if (propertyKey == SearchBoxProperties.SEARCH_BOX_HINT_TEXT) {
                        observedHints.add(
                                mPropertyModel.get(SearchBoxProperties.SEARCH_BOX_HINT_TEXT));
                    }
                });

        mMediator.maybeStartHintAnimation();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        assertTrue(observedHints.isEmpty());
        assertRestingUIState();
    }

    @Test
    @EnableFeatures({
        ENABLE_NTP_PLUS_BUTTON,
        ChromeFeatureList.IPH_NTP_FUSEBOX_ANIMATION + ":x_animate_hint_text/true"
    })
    public void testHintAnimation_cyclesHintTextWhenParamEnabled() {
        stubInitializedTracker(true);
        List<String> observedHints = new ArrayList<>();
        mPropertyModel.addObserver(
                (source, propertyKey) -> {
                    if (propertyKey == SearchBoxProperties.SEARCH_BOX_HINT_TEXT) {
                        observedHints.add(
                                mPropertyModel.get(SearchBoxProperties.SEARCH_BOX_HINT_TEXT));
                    }
                });

        mMediator.maybeStartHintAnimation();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        assertEquals(
                List.of(
                        mContext.getString(R.string.ntp_search_box_hint_make_a_plan),
                        mContext.getString(R.string.ntp_search_box_hint_ask_about_tab),
                        DEFAULT_HINT),
                observedHints);
        assertRestingUIState();
    }
}
