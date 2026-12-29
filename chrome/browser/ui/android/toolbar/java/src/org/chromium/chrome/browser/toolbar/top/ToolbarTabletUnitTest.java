// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.chrome.browser.toolbar.top;

import static android.view.View.MeasureSpec.EXACTLY;
import static android.view.View.MeasureSpec.UNSPECIFIED;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.AdditionalMatchers.geq;
import static org.mockito.AdditionalMatchers.lt;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.toolbar.top.ToolbarUtils.ToolbarComponentId.ADAPTIVE_BUTTON;
import static org.chromium.chrome.browser.toolbar.top.ToolbarUtils.ToolbarComponentId.BACK;
import static org.chromium.chrome.browser.toolbar.top.ToolbarUtils.ToolbarComponentId.FORWARD;
import static org.chromium.chrome.browser.toolbar.top.ToolbarUtils.ToolbarComponentId.HOME;
import static org.chromium.chrome.browser.toolbar.top.ToolbarUtils.ToolbarComponentId.INCOGNITO_INDICATOR;
import static org.chromium.chrome.browser.toolbar.top.ToolbarUtils.ToolbarComponentId.MENU;
import static org.chromium.chrome.browser.toolbar.top.ToolbarUtils.ToolbarComponentId.OMNIBOX_BOOKMARK;
import static org.chromium.chrome.browser.toolbar.top.ToolbarUtils.ToolbarComponentId.OMNIBOX_INSTALL;
import static org.chromium.chrome.browser.toolbar.top.ToolbarUtils.ToolbarComponentId.OMNIBOX_LENS;
import static org.chromium.chrome.browser.toolbar.top.ToolbarUtils.ToolbarComponentId.OMNIBOX_MIC;
import static org.chromium.chrome.browser.toolbar.top.ToolbarUtils.ToolbarComponentId.OMNIBOX_ZOOM;
import static org.chromium.chrome.browser.toolbar.top.ToolbarUtils.ToolbarComponentId.PADDING;
import static org.chromium.chrome.browser.toolbar.top.ToolbarUtils.ToolbarComponentId.RELOAD;
import static org.chromium.chrome.browser.toolbar.top.ToolbarUtils.ToolbarComponentId.SIGNIN_BUTTON;
import static org.chromium.chrome.browser.toolbar.top.ToolbarUtils.ToolbarComponentId.TAB_SWITCHER;

import android.animation.ObjectAnimator;
import android.annotation.SuppressLint;
import android.app.Activity;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Rect;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.LayerDrawable;
import android.view.View;
import android.view.View.MeasureSpec;
import android.view.ViewGroup.LayoutParams;
import android.view.ViewGroup.MarginLayoutParams;
import android.widget.FrameLayout;
import android.widget.ImageButton;
import android.widget.ImageView;
import android.widget.LinearLayout;

import androidx.appcompat.content.res.AppCompatResources;
import androidx.core.widget.ImageViewCompat;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.stubbing.Answer;
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.layouts.toolbar.ToolbarWidthConsumer;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.omnibox.LocationBarCoordinator;
import org.chromium.chrome.browser.omnibox.LocationBarCoordinatorTablet;
import org.chromium.chrome.browser.omnibox.LocationBarLayout;
import org.chromium.chrome.browser.omnibox.NewTabPageDelegate;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxState;
import org.chromium.chrome.browser.omnibox.status.StatusCoordinator;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.IncognitoStateProvider;
import org.chromium.chrome.browser.tabmodel.IncognitoStateProvider.IncognitoStateObserver;
import org.chromium.chrome.browser.theme.ThemeColorProvider;
import org.chromium.chrome.browser.theme.ThemeColorProvider.TintObserver;
import org.chromium.chrome.browser.theme.ThemeUtils;
import org.chromium.chrome.browser.toolbar.R;
import org.chromium.chrome.browser.toolbar.ToolbarDataProvider;
import org.chromium.chrome.browser.toolbar.ToolbarProgressBar;
import org.chromium.chrome.browser.toolbar.ToolbarProgressBarAnimatingView;
import org.chromium.chrome.browser.toolbar.ToolbarTabController;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarButtonVariant;
import org.chromium.chrome.browser.toolbar.back_button.BackButtonCoordinator;
import org.chromium.chrome.browser.toolbar.download_button.DownloadButtonCoordinator;
import org.chromium.chrome.browser.toolbar.forward_button.ForwardButtonCoordinator;
import org.chromium.chrome.browser.toolbar.home_button.HomeButtonCoordinator;
import org.chromium.chrome.browser.toolbar.incognito.IncognitoIndicatorCoordinator;
import org.chromium.chrome.browser.toolbar.menu_button.MenuButtonCoordinator;
import org.chromium.chrome.browser.toolbar.optional_button.ButtonData.ButtonSpec;
import org.chromium.chrome.browser.toolbar.optional_button.ButtonDataImpl;
import org.chromium.chrome.browser.toolbar.reload_button.ReloadButtonCoordinator;
import org.chromium.chrome.browser.toolbar.signin_button.SigninButtonCoordinator;
import org.chromium.chrome.browser.toolbar.top.CaptureReadinessResult.TopToolbarAllowCaptureReason;
import org.chromium.chrome.browser.toolbar.top.CaptureReadinessResult.TopToolbarBlockCaptureReason;
import org.chromium.chrome.browser.toolbar.top.ToolbarUtils.ToolbarComponentId;
import org.chromium.chrome.browser.toolbar.top.TopToolbarCoordinator.ToolbarColorObserver;
import org.chromium.chrome.browser.toolbar.top.tab_strip.TabStripTransitionCoordinator;
import org.chromium.chrome.browser.ui.native_page.NativePage;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.chrome.browser.user_education.UserEducationHelper;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.omnibox.OmniboxFeatureList;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.widget.ChromeImageButton;
import org.chromium.ui.widget.ToastManager;
import org.chromium.url.JUnitTestGURLs;

import java.util.HashSet;
import java.util.Set;

/** Unit tests for @{@link ToolbarTablet} */
@RunWith(BaseRobolectricTestRunner.class)
public final class ToolbarTabletUnitTest {
    @Rule public MockitoRule mockitoRule = MockitoJUnit.rule();
    @Mock private LocationBarCoordinator mLocationBar;
    @Mock private LocationBarCoordinatorTablet mLocationBarTablet;
    @Mock private ToggleTabStackButtonCoordinator mTabSwitcherButtonCoordinator;
    @Mock private StatusCoordinator mStatusCoordinator;
    @Mock private MenuButtonCoordinator mMenuButtonCoordinator;
    @Mock private TabStripTransitionCoordinator mTabStripTransitionCoordinator;
    @Mock private ToolbarColorObserver mToolbarColorObserver;
    @Mock private ToolbarDataProvider mToolbarDataProvider;
    @Mock private ToolbarTabController mToolbarTabController;
    @Mock private ActivityLifecycleDispatcher mActivityLifecycleDispatcher;
    @Mock private NewTabPageDelegate mNewTabPageDelegate;
    @Mock private ReloadButtonCoordinator mReloadButtonCoordinator;
    @Mock private BackButtonCoordinator mBackButtonCoordinator;
    @Mock private HomeButtonCoordinator mHomeButtonCoordinator;
    @Mock private SigninButtonCoordinator mSigninButtonCoordinator;
    @Mock private DownloadButtonCoordinator mDownloadButtonCoordinator;
    @Mock private IncognitoIndicatorCoordinator mIncognitoIndicatorCoordinator;
    @Mock private ForwardButtonCoordinator mForwardButtonCoordinator;
    @Mock private ThemeColorProvider mThemeColorProvider;
    @Mock private IncognitoStateProvider mIncognitoStateProvider;
    @Mock private UserEducationHelper mUserEducationHelper;
    private final SettableMonotonicObservableSupplier<Tracker> mTrackerSupplier =
            ObservableSuppliers.createMonotonic();
    @Mock private Tracker mTracker;
    @Mock private NavigationPopup.HistoryDelegate mHistoryDelegate;
    @Mock private ToolbarWidthConsumer mLocationBarBookmarkButtonWidthConsumer;
    @Mock private ToolbarWidthConsumer mLocationBarInstallButtonWidthConsumer;
    @Mock private ToolbarWidthConsumer mLocationBarMicButtonWidthConsumer;
    @Mock private ToolbarWidthConsumer mLocationBarLensButtonWidthConsumer;
    @Mock private ToolbarWidthConsumer mLocationBarZoomButtonWidthConsumer;
    @Mock private WindowAndroid mWindowAndroid;

    private Activity mActivity;
    private OmniboxResourceProvider mOmniboxResourceProvider;
    private ToolbarTablet mToolbarTablet;
    private LinearLayout mToolbarTabletLayout;
    private ImageButton mHomeButton;
    private ImageButton mReloadingButton;
    private ImageButton mBackButton;
    private ChromeImageButton mForwardButton;
    private ImageButton mBookmarkButton;
    private ToolbarProgressBar mProgressBar;
    private Set<TintObserver> mTintObservers;
    private Set<IncognitoStateObserver> mIncognitoStateObservers;
    private final SettableNonNullObservableSupplier<Integer> mFuseboxStateSupplier =
            ObservableSuppliers.createNonNull(FuseboxState.DISABLED);
    private final MarginLayoutParams mLayoutParams = new MarginLayoutParams(100, 100);

    private final Answer<Object> mAddIncognitoObserverInIncognitoMode =
            (invocation) -> {
                IncognitoStateObserver observer = invocation.getArgument(0);
                observer.onIncognitoStateChanged(/* isIncognito= */ true);
                return null;
            };
    private ImageView mToolbarHairline;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mOmniboxResourceProvider =
                new OmniboxResourceProvider(mActivity, BrandedColorScheme.APP_DEFAULT);

        mTintObservers = new HashSet<>();
        doAnswer(
                        invocation -> {
                            mTintObservers.add((TintObserver) invocation.getArguments()[0]);
                            return null;
                        })
                .when(mThemeColorProvider)
                .addTintObserver(any());

        mIncognitoStateObservers = new HashSet<>();
        doAnswer(
                        invocation -> {
                            mIncognitoStateObservers.add(
                                    (IncognitoStateObserver) invocation.getArguments()[0]);
                            return null;
                        })
                .when(mIncognitoStateProvider)
                .addIncognitoStateObserverAndTrigger(any());

        FrameLayout rootView = new FrameLayout(mActivity);
        mToolbarHairline = new ImageView(mActivity);
        mToolbarHairline.setId(R.id.toolbar_hairline);
        mToolbarHairline.setVisibility(View.VISIBLE);
        rootView.addView(mToolbarHairline);

        ToolbarTablet realView =
                (ToolbarTablet)
                        mActivity.getLayoutInflater().inflate(R.layout.toolbar_tablet, null);
        realView.setLayoutParams(mLayoutParams);
        rootView.addView(realView);
        realView.onAttachedToWindow();
        realView.setIsBottomMostTopControlsLayer(false);
        mToolbarTablet = realView;
        when(mLocationBar.getTabletCoordinator()).thenReturn(mLocationBarTablet);
        when(mLocationBar.getBookmarkButtonToolbarWidthConsumer())
                .thenReturn(mLocationBarBookmarkButtonWidthConsumer);
        when(mLocationBar.getInstallButtonToolbarWidthConsumer())
                .thenReturn(mLocationBarInstallButtonWidthConsumer);
        when(mLocationBar.getMicButtonToolbarWidthConsumer())
                .thenReturn(mLocationBarMicButtonWidthConsumer);
        when(mLocationBar.getLensButtonToolbarWidthConsumer())
                .thenReturn(mLocationBarLensButtonWidthConsumer);
        when(mLocationBar.getZoomButtonToolbarWidthConsumer())
                .thenReturn(mLocationBarZoomButtonWidthConsumer);
        when(mLocationBar.getFuseboxStateSupplier()).thenReturn(mFuseboxStateSupplier);
        mToolbarTablet.setLocationBarCoordinator(mLocationBar);
        LocationBarLayout locationBarLayout = mToolbarTablet.findViewById(R.id.location_bar);
        locationBarLayout.setStatusCoordinatorForTesting(mStatusCoordinator);
        mToolbarTablet.setMenuButtonCoordinatorForTesting(mMenuButtonCoordinator);
        mToolbarTablet.setTabStripTransitionCoordinator(mTabStripTransitionCoordinator);
        mToolbarTablet.setToolbarColorObserver(mToolbarColorObserver);
        mToolbarTablet.setReloadButtonCoordinatorForTesting(mReloadButtonCoordinator);
        mToolbarTablet.setBackButtonCoordinatorForTesting(mBackButtonCoordinator);
        mToolbarTablet.setSigninButtonCoordinatorForTesting(mSigninButtonCoordinator);
        mToolbarTablet.setHomeButtonWidthConsumerForTesting(mHomeButtonCoordinator);
        mToolbarTablet.setTabStackButtonCoordinatorForTesting(mTabSwitcherButtonCoordinator);
        mToolbarTablet.setIncognitoIndicatorCoordinatorForTesting(mIncognitoIndicatorCoordinator);
        mToolbarTablet.ensureOptionalButtonWidthConsumerForTesting();
        mToolbarTablet.ensureLocationBarMidWidthConsumer();
        mToolbarTabletLayout = mToolbarTablet.findViewById(R.id.toolbar_tablet_layout);
        mToolbarTablet.ensurePaddingWidthConsumer();

        mHomeButton = mToolbarTablet.findViewById(R.id.home_button);
        mBackButton = mToolbarTablet.findViewById(R.id.back_button);
        mForwardButton = mToolbarTablet.findViewById(R.id.forward_button);
        mReloadingButton = mToolbarTablet.findViewById(R.id.refresh_button);
        mBookmarkButton = mToolbarTablet.findViewById(R.id.bookmark_button);
        mProgressBar = new ToolbarProgressBar(mActivity, null);
        mProgressBar.setAnimatingView(new ToolbarProgressBarAnimatingView(mActivity, null));
        when(mReloadButtonCoordinator.getFadeAnimator(false))
                .thenReturn(ObjectAnimator.ofFloat(mReloadingButton, View.ALPHA, 0.f));
        when(mReloadButtonCoordinator.getFadeAnimator(true))
                .thenReturn(ObjectAnimator.ofFloat(mReloadingButton, View.ALPHA, 1.f));
        when(mBackButtonCoordinator.getFadeAnimator(false))
                .thenReturn(ObjectAnimator.ofFloat(mReloadingButton, View.ALPHA, 0.f));
        when(mBackButtonCoordinator.getFadeAnimator(true))
                .thenReturn(ObjectAnimator.ofFloat(mReloadingButton, View.ALPHA, 1.f));

        int buttonWidth =
                mToolbarTablet
                        .getContext()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.toolbar_button_width);

        doReturn(buttonWidth)
                .when(mHomeButtonCoordinator)
                .updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        doReturn(0)
                .when(mHomeButtonCoordinator)
                .updateVisibility(lt(buttonWidth), anyInt(), anyInt());

        doReturn(buttonWidth)
                .when(mReloadButtonCoordinator)
                .updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        doReturn(0)
                .when(mReloadButtonCoordinator)
                .updateVisibility(lt(buttonWidth), anyInt(), anyInt());

        doReturn(buttonWidth)
                .when(mBackButtonCoordinator)
                .updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        doReturn(0)
                .when(mBackButtonCoordinator)
                .updateVisibility(lt(buttonWidth), anyInt(), anyInt());

        doReturn(buttonWidth)
                .when(mTabSwitcherButtonCoordinator)
                .updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        doReturn(0)
                .when(mTabSwitcherButtonCoordinator)
                .updateVisibility(lt(buttonWidth), anyInt(), anyInt());

        doReturn(buttonWidth)
                .when(mMenuButtonCoordinator)
                .updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        doReturn(0)
                .when(mMenuButtonCoordinator)
                .updateVisibility(lt(buttonWidth), anyInt(), anyInt());

        doReturn(buttonWidth * 3)
                .when(mIncognitoIndicatorCoordinator)
                .updateVisibility(anyInt(), anyInt(), anyInt());

        mockToolbarWidthConsumer(mLocationBarBookmarkButtonWidthConsumer, buttonWidth);
        mockToolbarWidthConsumer(mLocationBarInstallButtonWidthConsumer, buttonWidth);
        mockToolbarWidthConsumer(mLocationBarMicButtonWidthConsumer, buttonWidth);
        mockToolbarWidthConsumer(mLocationBarLensButtonWidthConsumer, buttonWidth);
        mockToolbarWidthConsumer(mLocationBarZoomButtonWidthConsumer, buttonWidth);
        mockToolbarWidthConsumer(mSigninButtonCoordinator, buttonWidth);
        mockToolbarWidthConsumer(mDownloadButtonCoordinator, buttonWidth);

        mTrackerSupplier.set(mTracker);

        mForwardButtonCoordinator =
                new ForwardButtonCoordinator(
                        mActivity,
                        mToolbarDataProvider,
                        mToolbarTabController,
                        () -> mLocationBar,
                        mActivityLifecycleDispatcher,
                        mForwardButton,
                        mHistoryDelegate,
                        mThemeColorProvider,
                        mIncognitoStateProvider);
        mToolbarTablet.setForwardButtonCoordinatorForTesting(mForwardButtonCoordinator);
    }

    private static void mockToolbarWidthConsumer(ToolbarWidthConsumer consumer, int width) {
        doReturn(width).when(consumer).updateVisibility(geq(width), anyInt(), anyInt());
        doReturn(0).when(consumer).updateVisibility(lt(width), anyInt(), anyInt());
    }

    @After
    public void tearDown() {
        ToastManager.resetForTesting();
    }

    @Test
    public void testButtonPosition() {
        mToolbarTablet.onFinishInflate();
        assertEquals(
                "Home button position is not as expected",
                mHomeButton,
                mToolbarTabletLayout.getChildAt(0));
        assertEquals(
                "Back button position is not as expected",
                mBackButton,
                mToolbarTabletLayout.getChildAt(1));
        assertEquals(
                "Forward button position is not as expected",
                mForwardButton,
                mToolbarTabletLayout.getChildAt(2));
        assertEquals(
                "Reloading button position is not as expected",
                mReloadingButton,
                mToolbarTabletLayout.getChildAt(3));
    }

    @Test
    public void testTtcButtonHiddenUntilWanted() {
        View ttcButton = mToolbarTablet.findViewById(R.id.ttc_toolbar_button);
        assertNotNull(ttcButton);
        assertEquals(View.GONE, ttcButton.getVisibility());

        mToolbarTablet.setTtcButtonState(
                /* wanted= */ false, /* active= */ false, /* onClickListener= */ null);
        assertEquals(View.GONE, ttcButton.getVisibility());
    }

    @Test
    public void testTtcShortcutDoesNotTakeOptionalButton() {
        updateOptionalButton(
                /* buttonVariant= */ AdaptiveToolbarButtonVariant.SHARE,
                R.string.adaptive_toolbar_button_preference_share);
        assertEquals(
                View.VISIBLE, mToolbarTablet.getOptionalButtonViewForTesting().getVisibility());

        // The dedicated TTC button shows the TTC shortcut on large screens.
        updateOptionalButton(
                /* buttonVariant= */ AdaptiveToolbarButtonVariant.TTC, /* tooltipTextResId= */ 0);
        assertEquals(View.GONE, mToolbarTablet.getOptionalButtonViewForTesting().getVisibility());
    }

    @Test
    public void testTtcButtonActiveState() {
        View ttcButton = mToolbarTablet.findViewById(R.id.ttc_toolbar_button);
        Drawable defaultBackground = ttcButton.getBackground();

        mToolbarTablet.setTtcButtonState(
                /* wanted= */ false, /* active= */ true, /* onClickListener= */ null);
        assertTrue(ttcButton.isActivated());
        assertNotEquals(defaultBackground, ttcButton.getBackground());
        assertTrue(ttcButton.getBackground() instanceof LayerDrawable);
        LayerDrawable activeBackground = (LayerDrawable) ttcButton.getBackground();
        int expectedSize =
                ttcButton.getResources().getDimensionPixelSize(R.dimen.large_icon_background_size);
        assertEquals(expectedSize, activeBackground.getLayerWidth(0));
        assertEquals(expectedSize, activeBackground.getLayerHeight(0));
        // Keep the active highlight a centered circle even inside non-square button bounds.
        activeBackground.setBounds(0, 0, expectedSize + 8, expectedSize + 16);
        assertEquals(
                new Rect(4, 8, expectedSize + 4, expectedSize + 8),
                activeBackground.getDrawable(0).getBounds());

        // Back to the default background once the session ends.
        mToolbarTablet.setTtcButtonState(
                /* wanted= */ false, /* active= */ false, /* onClickListener= */ null);
        assertFalse(ttcButton.isActivated());
        assertEquals(defaultBackground, ttcButton.getBackground());
    }

    @Test
    public void testTtcButtonClick() {
        View ttcButton = mToolbarTablet.findViewById(R.id.ttc_toolbar_button);
        int[] clicks = {0};
        mToolbarTablet.setTtcButtonState(
                /* wanted= */ false, /* active= */ false, v -> clicks[0]++);

        ttcButton.performClick();
        assertEquals(1, clicks[0]);
    }

    @Test
    public void testIsShowingNtp_usesTabUrl() {
        mToolbarTablet.initialize(
                mToolbarDataProvider,
                null,
                mMenuButtonCoordinator,
                mTabSwitcherButtonCoordinator,
                null,
                mUserEducationHelper,
                mTrackerSupplier,
                mProgressBar,
                mReloadButtonCoordinator,
                mBackButtonCoordinator,
                mForwardButtonCoordinator,
                mHomeButtonCoordinator,
                mSigninButtonCoordinator,
                mDownloadButtonCoordinator,
                mThemeColorProvider,
                mIncognitoStateProvider,
                /* incognitoWindowCountSupplier= */ () -> 1,
                mWindowAndroid,
                mOmniboxResourceProvider);
        assertFalse(mToolbarTablet.isShowingNtp());

        Tab tab = mock(Tab.class);
        when(mToolbarDataProvider.getTab()).thenReturn(tab);
        when(tab.getUrl()).thenReturn(JUnitTestGURLs.NTP_URL);
        assertTrue(mToolbarTablet.isShowingNtp());

        when(tab.getUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);
        assertFalse(mToolbarTablet.isShowingNtp());

        // Native NTP whose URL is not recognized as an NTP URL.
        NativePage nativePage = mock(NativePage.class);
        when(nativePage.getHost()).thenReturn(UrlConstants.NTP_HOST);
        when(tab.isNativePage()).thenReturn(true);
        when(tab.getNativePage()).thenReturn(nativePage);
        assertTrue(mToolbarTablet.isShowingNtp());
    }

    @Test
    public void testInitialize_configuresSigninButtonCoordinator() {
        mToolbarTablet.initialize(
                mToolbarDataProvider,
                null,
                mMenuButtonCoordinator,
                mTabSwitcherButtonCoordinator,
                null,
                mUserEducationHelper,
                mTrackerSupplier,
                mProgressBar,
                mReloadButtonCoordinator,
                mBackButtonCoordinator,
                mForwardButtonCoordinator,
                mHomeButtonCoordinator,
                mSigninButtonCoordinator,
                mDownloadButtonCoordinator,
                mThemeColorProvider,
                mIncognitoStateProvider,
                /* incognitoWindowCountSupplier= */ () -> 1,
                mWindowAndroid,
                mOmniboxResourceProvider);

        verify(mSigninButtonCoordinator).setShowOnAllPages(true);
        verify(mSigninButtonCoordinator).setShowAccountMenuInPopup(true);
    }

    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    @Test
    public void testButtonPositionIncognito() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        doAnswer(mAddIncognitoObserverInIncognitoMode)
                .when(mIncognitoStateProvider)
                .addIncognitoStateObserverAndTrigger(any());

        mToolbarTablet.onFinishInflate();
        mToolbarTablet.initialize(
                mToolbarDataProvider,
                null,
                mMenuButtonCoordinator,
                mTabSwitcherButtonCoordinator,
                null,
                mUserEducationHelper,
                mTrackerSupplier,
                mProgressBar,
                mReloadButtonCoordinator,
                mBackButtonCoordinator,
                mForwardButtonCoordinator,
                mHomeButtonCoordinator,
                mSigninButtonCoordinator,
                mDownloadButtonCoordinator,
                mThemeColorProvider,
                mIncognitoStateProvider,
                /* incognitoWindowCountSupplier= */ () -> 1,
                mWindowAndroid,
                mOmniboxResourceProvider);
        when(mToolbarDataProvider.getNewTabPageDelegate()).thenReturn(mNewTabPageDelegate);
        when(mToolbarDataProvider.isIncognitoBranded()).thenReturn(true);
        mToolbarTablet.onTabOrModelChanged();

        assertEquals(
                "Home button position is not as expected",
                mHomeButton,
                mToolbarTabletLayout.getChildAt(0));
        assertEquals(
                "Back button position is not as expected",
                mBackButton,
                mToolbarTabletLayout.getChildAt(1));
        assertEquals(
                "Forward button position is not as expected",
                mForwardButton,
                mToolbarTabletLayout.getChildAt(2));
        assertEquals(
                "Reloading button position is not as expected",
                mReloadingButton,
                mToolbarTabletLayout.getChildAt(3));
        View incognitoIndicator = mToolbarTabletLayout.findViewById(R.id.incognito_indicator);
        assertNotNull("Incognito indicator is not inflated", incognitoIndicator);
        assertEquals(
                "Incognito indicator visibility is not as expected.",
                View.VISIBLE,
                incognitoIndicator.getVisibility());
    }

    @Test
    public void testButtonPosition_ShutoffToolbarReordering() {
        mToolbarTablet.onFinishInflate();

        assertEquals(
                "Home button position is not as expected for TSR disable Toolbar reordering",
                mHomeButton,
                mToolbarTabletLayout.getChildAt(0));
        assertEquals(
                "Back button position is not as expected for TSR disable Toolbar reordering",
                mBackButton,
                mToolbarTabletLayout.getChildAt(1));
        assertEquals(
                "Forward button position is not as expected for TSR disable Toolbar reordering",
                mForwardButton,
                mToolbarTabletLayout.getChildAt(2));
        assertEquals(
                "Reloading button position is not as expected for TSR disable Toolbar reordering",
                mReloadingButton,
                mToolbarTabletLayout.getChildAt(3));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void onMeasureIncognito_flipIncognitoVisibility() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        doAnswer(mAddIncognitoObserverInIncognitoMode)
                .when(mIncognitoStateProvider)
                .addIncognitoStateObserverAndTrigger(any());

        mToolbarTablet.onFinishInflate();
        mToolbarTablet.initialize(
                mToolbarDataProvider,
                null,
                mMenuButtonCoordinator,
                mTabSwitcherButtonCoordinator,
                null,
                mUserEducationHelper,
                mTrackerSupplier,
                mProgressBar,
                mReloadButtonCoordinator,
                mBackButtonCoordinator,
                mForwardButtonCoordinator,
                mHomeButtonCoordinator,
                mSigninButtonCoordinator,
                mDownloadButtonCoordinator,
                mThemeColorProvider,
                mIncognitoStateProvider,
                /* incognitoWindowCountSupplier= */ () -> 1,
                mWindowAndroid,
                mOmniboxResourceProvider);
        when(mToolbarDataProvider.getNewTabPageDelegate()).thenReturn(mNewTabPageDelegate);
        when(mToolbarDataProvider.isIncognitoBranded()).thenReturn(true);
        mToolbarTablet.onTabOrModelChanged();
        View incognitoIndicator = mToolbarTablet.findViewById(R.id.incognito_indicator);
        assertNotNull(incognitoIndicator);
        // Measure with wide width - indicator visible
        mToolbarTablet.measure(700, 300);
        assertEquals(
                "Incognito indicator visibility is not as expected.",
                View.VISIBLE,
                incognitoIndicator.getVisibility());

        // Measure with smaller width - indicator invisible
        mToolbarTablet.measure(300, 300);
        assertEquals(
                "Incognito indicator visibility is not as expected.",
                View.GONE,
                incognitoIndicator.getVisibility());
    }

    @Test
    public void testSetTabSwitcherModeOff_toolbarStillVisible() {
        assertEquals(
                "Initial Toolbar visibility is not as expected",
                View.VISIBLE,
                mToolbarTablet.getVisibility());
        // Call
        mToolbarTablet.setTabSwitcherMode(false);
        assertEquals(
                "Toolbar visibility is not as expected",
                View.VISIBLE,
                mToolbarTablet.getVisibility());
        verify(mLocationBar).setUrlBarFocusable(true);
    }

    @Test
    public void testSetTabSwitcherModeOn_toolbarStillVisible() {
        assertEquals(
                "Initial Toolbar visibility is not as expected",
                View.VISIBLE,
                mToolbarTablet.getVisibility());
        // Call
        mToolbarTablet.setTabSwitcherMode(true);
        assertEquals(
                "Toolbar visibility is not as expected",
                View.VISIBLE,
                mToolbarTablet.getVisibility());
        verify(mLocationBar).setUrlBarFocusable(false);
    }

    @Test
    public void testUpdateForwardButtonVisibility() {
        mToolbarTablet.onFinishInflate();
        mToolbarTablet.initialize(
                mToolbarDataProvider,
                null,
                mMenuButtonCoordinator,
                mTabSwitcherButtonCoordinator,
                null,
                mUserEducationHelper,
                mTrackerSupplier,
                mProgressBar,
                mReloadButtonCoordinator,
                mBackButtonCoordinator,
                mForwardButtonCoordinator,
                mHomeButtonCoordinator,
                mSigninButtonCoordinator,
                mDownloadButtonCoordinator,
                mThemeColorProvider,
                mIncognitoStateProvider,
                /* incognitoWindowCountSupplier= */ () -> 1,
                mWindowAndroid,
                mOmniboxResourceProvider);
        ImageButton btn = mToolbarTablet.findViewById(R.id.forward_button);

        doReturn(null).when(mToolbarDataProvider).getTab();
        mToolbarTablet.updateButtonVisibility();
        assertFalse("Button should not be enabled", btn.isEnabled());
        assertFalse("Button should not be focused", btn.isFocusable());

        Tab tab = mock(Tab.class);
        doReturn(false).when(tab).canGoForward();
        doReturn(tab).when(mToolbarDataProvider).getTab();
        mToolbarTablet.updateButtonVisibility();
        assertFalse("Button should not be enabled", btn.isEnabled());
        assertFalse("Button should not be focused", btn.isFocusable());

        doReturn(true).when(tab).canGoForward();
        mToolbarTablet.updateButtonVisibility();
        assertTrue("Button should be enabled", btn.isEnabled());
        assertTrue("Button should be focused", btn.isFocusable());
    }

    @Test
    public void testIsReadyForTextureCapture_HasFocus() {
        mToolbarTablet.onUrlFocusChange(/* hasFocus= */ true);
        CaptureReadinessResult result = mToolbarTablet.isReadyForTextureCapture();
        assertFalse(result.isReady);
        assertEquals(TopToolbarBlockCaptureReason.URL_BAR_HAS_FOCUS, result.blockReason);
        mToolbarTablet.onUrlFocusChange(/* hasFocus= */ false);

        doReturn(true).when(mLocationBar).isUrlBarFocusedWithoutAnimation();
        result = mToolbarTablet.isReadyForTextureCapture();
        assertFalse(result.isReady);
        assertEquals(TopToolbarBlockCaptureReason.URL_BAR_HAS_FOCUS, result.blockReason);
    }

    @Test
    public void testIsReadyForTextureCapture_inLayout() {
        mToolbarTablet.requestLayout();
        CaptureReadinessResult result = mToolbarTablet.isReadyForTextureCapture();
        assertFalse(result.isReady);
        assertEquals(TopToolbarBlockCaptureReason.LAYOUT_REQUESTED, result.blockReason);
    }

    @Test
    public void testOptionalButtonTooltipText() {
        updateOptionalButton(
                /* buttonVariant= */ AdaptiveToolbarButtonVariant.READER_MODE,
                /* tooltipTextResId= */ 0);
        assertEquals(
                mActivity.getString(R.string.actionbar_share),
                mToolbarTablet.getOptionalButtonViewForTesting().getTooltipText());

        // Test whether share button tooltip Text is set correctly.
        updateOptionalButton(
                /* buttonVariant= */ AdaptiveToolbarButtonVariant.SHARE,
                R.string.adaptive_toolbar_button_preference_share);
        assertEquals(
                mActivity
                        .getResources()
                        .getString(R.string.adaptive_toolbar_button_preference_share),
                mToolbarTablet.getOptionalButtonViewForTesting().getTooltipText());

        // Test whether voice search button tooltip Text is set correctly.
        updateOptionalButton(
                /* buttonVariant= */ AdaptiveToolbarButtonVariant.VOICE,
                R.string.adaptive_toolbar_button_preference_voice_search);
        assertEquals(
                mActivity
                        .getResources()
                        .getString(R.string.adaptive_toolbar_button_preference_voice_search),
                mToolbarTablet.getOptionalButtonViewForTesting().getTooltipText());

        // Test whether new tab button tooltip Text is set correctly.
        updateOptionalButton(
                /* buttonVariant= */ AdaptiveToolbarButtonVariant.NEW_TAB, R.string.new_tab_title);
        assertEquals(
                mActivity.getResources().getString(R.string.new_tab_title),
                mToolbarTablet.getOptionalButtonViewForTesting().getTooltipText());
    }

    @Test
    public void testOptionalButtonPadding() {
        updateOptionalButton(
                /* buttonVariant= */ AdaptiveToolbarButtonVariant.READER_MODE,
                /* tooltipTextResId= */ 0);
        assertEquals(
                mActivity
                        .getResources()
                        .getDimensionPixelSize(
                                R.dimen.optional_toolbar_tablet_button_padding_start),
                mToolbarTablet.getOptionalButtonViewForTesting().getPaddingStart());
        assertEquals(
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.optional_toolbar_tablet_button_padding_top),
                mToolbarTablet.getOptionalButtonViewForTesting().getPaddingTop());
    }

    @Test
    public void testIsReadyForTextureCapture_InTabSwitcher() {
        mToolbarTablet.setTabSwitcherMode(/* inTabSwitcherMode= */ true);
        CaptureReadinessResult result = mToolbarTablet.isReadyForTextureCapture();
        assertFalse(result.isReady);
        assertEquals(TopToolbarBlockCaptureReason.TAB_SWITCHER_MODE, result.blockReason);
    }

    @Test
    public void testIsReadyForTextureCapture_Snapshot() {
        mToolbarTablet.measure(300, 300);
        mToolbarTablet.layout(0, 0, 0, 0);
        {
            CaptureReadinessResult result = mToolbarTablet.isReadyForTextureCapture();
            assertTrue(result.isReady);
            assertEquals(TopToolbarAllowCaptureReason.SNAPSHOT_DIFFERENCE, result.allowReason);
            assertEquals(ToolbarSnapshotDifference.NULL, result.snapshotDifference);
        }

        {
            CaptureReadinessResult result = mToolbarTablet.isReadyForTextureCapture();
            assertTrue(result.isReady);
        }

        mToolbarTablet.setTextureCaptureMode(/* textureMode= */ true);

        {
            CaptureReadinessResult result = mToolbarTablet.isReadyForTextureCapture();
            assertFalse(result.isReady);
            assertEquals(TopToolbarBlockCaptureReason.SNAPSHOT_SAME, result.blockReason);
        }

        mToolbarTablet.updateBookmarkButton(/* isBookmarked= */ true, /* editingAllowed= */ true);
        // Updating the bookmark icon requests a layout; complete it so capture is not blocked.
        mToolbarTablet.measure(300, 300);
        mToolbarTablet.layout(0, 0, 0, 0);

        {
            CaptureReadinessResult result = mToolbarTablet.isReadyForTextureCapture();
            assertTrue(result.isReady);
            assertEquals(TopToolbarAllowCaptureReason.SNAPSHOT_DIFFERENCE, result.allowReason);
            assertEquals(ToolbarSnapshotDifference.BOOKMARK_BUTTON, result.snapshotDifference);
        }
    }

    @Test
    public void testThemeColorChange() {
        int color = Color.BLACK;
        mToolbarTablet.onThemeColorChanged(color, false);
        // Verify that ToolbarColorObserver is notified of the color change.
        verify(mToolbarColorObserver).onToolbarColorChanged(color);
    }

    @Test
    public void testOnTintChanged_UnfocusedActivityTint() {
        var tint =
                ThemeUtils.getThemedToolbarIconTint(
                        mToolbarTablet.getContext(), BrandedColorScheme.APP_DEFAULT);
        var unfocusedTint =
                ThemeUtils.getThemedToolbarIconTintForActivityState(
                        mToolbarTablet.getContext(),
                        BrandedColorScheme.APP_DEFAULT,
                        /* isActivityFocused= */ false);
        doReturn(tint).when(mThemeColorProvider).getTint();
        doReturn(tint).when(mThemeColorProvider).getActivityFocusTint();

        // Setup.
        updateOptionalButton(
                /* buttonVariant= */ AdaptiveToolbarButtonVariant.NEW_TAB,
                R.string.adaptive_toolbar_button_preference_new_tab);
        for (TintObserver observer : mTintObservers) {
            observer.onTintChanged(
                    tint, tint, /* unfocusedAlpha= */ 1.0f, BrandedColorScheme.APP_DEFAULT);
        }

        // Verify the toolbar icon tints, assuming that the activity is initially focused.
        verifyToolbarIconTints(tint, tint);

        // Simulate a tint change triggered when the activity loses focus.
        for (TintObserver observer : mTintObservers) {
            observer.onTintChanged(
                    tint,
                    unfocusedTint,
                    /* unfocusedAlpha= */ 0.5f,
                    BrandedColorScheme.APP_DEFAULT);
        }
        mToolbarTablet.onTintChanged(
                tint, unfocusedTint, /* unfocusedAlpha= */ 0.5f, BrandedColorScheme.APP_DEFAULT);

        // Verify the icon tints for the unfocused activity.
        verifyToolbarIconTints(tint, unfocusedTint);
    }

    @SuppressLint("WrongCall")
    @Test
    public void testResizeTabletToolbar_buttonsShowInRankedOrder() {
        int locationBarMidWidth = 200;
        int padding =
                mToolbarTablet
                                .getContext()
                                .getResources()
                                .getDimensionPixelSize(R.dimen.tablet_toolbar_start_padding)
                        * 2;

        int buttonWidth =
                mToolbarTablet
                        .getContext()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.toolbar_button_width);
        updateOptionalButton(
                /* buttonVariant= */ AdaptiveToolbarButtonVariant.SHARE,
                R.string.adaptive_toolbar_button_preference_share);

        mToolbarTablet.onMeasure(MeasureSpec.makeMeasureSpec(0, EXACTLY), UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(Set.of());

        mToolbarTablet.onMeasure(MeasureSpec.makeMeasureSpec(padding, EXACTLY), UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(Set.of(PADDING));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(padding + buttonWidth, EXACTLY), UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(Set.of(PADDING, MENU));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(padding + 2 * buttonWidth, EXACTLY), UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(Set.of(PADDING, MENU, TAB_SWITCHER));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(
                        padding + 2 * buttonWidth + (locationBarMidWidth / 2), EXACTLY),
                UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(Set.of(PADDING, MENU, TAB_SWITCHER));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(
                        padding + 2 * buttonWidth + locationBarMidWidth, EXACTLY),
                UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(Set.of(PADDING, MENU, TAB_SWITCHER));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(
                        padding + 3 * buttonWidth + locationBarMidWidth, EXACTLY),
                UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(Set.of(PADDING, MENU, TAB_SWITCHER, BACK));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(
                        padding + 6 * buttonWidth + locationBarMidWidth, EXACTLY),
                UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(
                Set.of(PADDING, MENU, TAB_SWITCHER, BACK, INCOGNITO_INDICATOR));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(
                        padding + 7 * buttonWidth + locationBarMidWidth, EXACTLY),
                UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(
                Set.of(PADDING, MENU, TAB_SWITCHER, BACK, INCOGNITO_INDICATOR, ADAPTIVE_BUTTON));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(
                        padding + 8 * buttonWidth + locationBarMidWidth, EXACTLY),
                UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(
                Set.of(
                        PADDING,
                        MENU,
                        TAB_SWITCHER,
                        BACK,
                        INCOGNITO_INDICATOR,
                        ADAPTIVE_BUTTON,
                        SIGNIN_BUTTON));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(
                        padding + 9 * buttonWidth + locationBarMidWidth, EXACTLY),
                UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(
                Set.of(
                        PADDING,
                        MENU,
                        TAB_SWITCHER,
                        BACK,
                        INCOGNITO_INDICATOR,
                        ADAPTIVE_BUTTON,
                        SIGNIN_BUTTON,
                        RELOAD));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(
                        padding + 10 * buttonWidth + locationBarMidWidth, EXACTLY),
                UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(
                Set.of(
                        PADDING,
                        MENU,
                        TAB_SWITCHER,
                        BACK,
                        INCOGNITO_INDICATOR,
                        ADAPTIVE_BUTTON,
                        SIGNIN_BUTTON,
                        RELOAD,
                        FORWARD));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(
                        padding + 11 * buttonWidth + locationBarMidWidth, EXACTLY),
                UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(
                Set.of(
                        PADDING,
                        MENU,
                        TAB_SWITCHER,
                        BACK,
                        INCOGNITO_INDICATOR,
                        ADAPTIVE_BUTTON,
                        SIGNIN_BUTTON,
                        RELOAD,
                        FORWARD,
                        HOME));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(
                        padding + 12 * buttonWidth + locationBarMidWidth, EXACTLY),
                UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(
                Set.of(
                        PADDING,
                        MENU,
                        TAB_SWITCHER,
                        BACK,
                        INCOGNITO_INDICATOR,
                        ADAPTIVE_BUTTON,
                        SIGNIN_BUTTON,
                        RELOAD,
                        FORWARD,
                        HOME,
                        OMNIBOX_BOOKMARK));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(
                        padding + 13 * buttonWidth + locationBarMidWidth, EXACTLY),
                UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(
                Set.of(
                        PADDING,
                        MENU,
                        TAB_SWITCHER,
                        BACK,
                        INCOGNITO_INDICATOR,
                        ADAPTIVE_BUTTON,
                        SIGNIN_BUTTON,
                        RELOAD,
                        FORWARD,
                        HOME,
                        OMNIBOX_BOOKMARK,
                        OMNIBOX_ZOOM));
    }

    @SuppressLint("WrongCall")
    @Test
    public void testResizeTabletToolbar_buttonsHideInRankedOrder() {
        int locationBarMidWidth = 200;
        int padding =
                mToolbarTablet
                                .getContext()
                                .getResources()
                                .getDimensionPixelSize(R.dimen.tablet_toolbar_start_padding)
                        * 2;

        int buttonWidth =
                mToolbarTablet
                        .getContext()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.toolbar_button_width);
        updateOptionalButton(
                /* buttonVariant= */ AdaptiveToolbarButtonVariant.SHARE,
                R.string.adaptive_toolbar_button_preference_share);

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(
                        padding + 13 * buttonWidth + locationBarMidWidth, EXACTLY),
                UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(
                Set.of(
                        PADDING,
                        MENU,
                        TAB_SWITCHER,
                        BACK,
                        INCOGNITO_INDICATOR,
                        ADAPTIVE_BUTTON,
                        SIGNIN_BUTTON,
                        RELOAD,
                        FORWARD,
                        HOME,
                        OMNIBOX_BOOKMARK,
                        OMNIBOX_ZOOM));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(
                        padding + 12 * buttonWidth + locationBarMidWidth, EXACTLY),
                UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(
                Set.of(
                        PADDING,
                        MENU,
                        TAB_SWITCHER,
                        BACK,
                        INCOGNITO_INDICATOR,
                        ADAPTIVE_BUTTON,
                        SIGNIN_BUTTON,
                        RELOAD,
                        FORWARD,
                        HOME,
                        OMNIBOX_BOOKMARK));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(
                        padding + 11 * buttonWidth + locationBarMidWidth, EXACTLY),
                UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(
                Set.of(
                        PADDING,
                        MENU,
                        TAB_SWITCHER,
                        BACK,
                        INCOGNITO_INDICATOR,
                        ADAPTIVE_BUTTON,
                        SIGNIN_BUTTON,
                        RELOAD,
                        FORWARD,
                        HOME));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(
                        padding + 10 * buttonWidth + locationBarMidWidth, EXACTLY),
                UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(
                Set.of(
                        PADDING,
                        MENU,
                        TAB_SWITCHER,
                        BACK,
                        INCOGNITO_INDICATOR,
                        ADAPTIVE_BUTTON,
                        SIGNIN_BUTTON,
                        RELOAD,
                        FORWARD));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(
                        padding + 9 * buttonWidth + locationBarMidWidth, EXACTLY),
                UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(
                Set.of(
                        PADDING,
                        MENU,
                        TAB_SWITCHER,
                        BACK,
                        INCOGNITO_INDICATOR,
                        ADAPTIVE_BUTTON,
                        SIGNIN_BUTTON,
                        RELOAD));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(
                        padding + 8 * buttonWidth + locationBarMidWidth, EXACTLY),
                UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(
                Set.of(
                        PADDING,
                        MENU,
                        TAB_SWITCHER,
                        BACK,
                        INCOGNITO_INDICATOR,
                        ADAPTIVE_BUTTON,
                        SIGNIN_BUTTON));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(
                        padding + 7 * buttonWidth + locationBarMidWidth, EXACTLY),
                UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(
                Set.of(PADDING, MENU, TAB_SWITCHER, BACK, INCOGNITO_INDICATOR, ADAPTIVE_BUTTON));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(
                        padding + 6 * buttonWidth + locationBarMidWidth, EXACTLY),
                UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(
                Set.of(PADDING, MENU, TAB_SWITCHER, BACK, INCOGNITO_INDICATOR));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(
                        padding + 3 * buttonWidth + locationBarMidWidth, EXACTLY),
                UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(Set.of(PADDING, MENU, TAB_SWITCHER, BACK));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(
                        padding + 2 * buttonWidth + locationBarMidWidth, EXACTLY),
                UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(Set.of(PADDING, MENU, TAB_SWITCHER));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(
                        padding + 2 * buttonWidth + (locationBarMidWidth / 2), EXACTLY),
                UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(Set.of(PADDING, MENU, TAB_SWITCHER));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(padding + 2 * buttonWidth, EXACTLY), UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(Set.of(PADDING, MENU, TAB_SWITCHER));

        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(padding + buttonWidth, EXACTLY), UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(Set.of(PADDING, MENU));

        mToolbarTablet.onMeasure(MeasureSpec.makeMeasureSpec(padding, EXACTLY), UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(Set.of(PADDING));

        mToolbarTablet.onMeasure(MeasureSpec.makeMeasureSpec(0, EXACTLY), UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(Set.of());
    }

    @SuppressLint("WrongCall")
    @Test
    public void testResizeTabletToolbar_toggleOptionalButtonHidden() {
        int locationBarMidWidth = 200;
        int padding =
                mToolbarTablet
                                .getContext()
                                .getResources()
                                .getDimensionPixelSize(R.dimen.tablet_toolbar_start_padding)
                        * 2;
        int buttonWidth =
                mToolbarTablet
                        .getContext()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.toolbar_button_width);
        int toolbarWidth = 11 * buttonWidth + locationBarMidWidth + padding;
        updateOptionalButton(
                /* buttonVariant= */ AdaptiveToolbarButtonVariant.SHARE,
                R.string.adaptive_toolbar_button_preference_share);

        setToolbarWidth(toolbarWidth);

        // The optional / adaptive button should be showing.
        mToolbarTablet.onMeasure(MeasureSpec.makeMeasureSpec(toolbarWidth, EXACTLY), UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(
                Set.of(
                        PADDING,
                        HOME,
                        BACK,
                        FORWARD,
                        RELOAD,
                        ADAPTIVE_BUTTON,
                        SIGNIN_BUTTON,
                        INCOGNITO_INDICATOR,
                        TAB_SWITCHER,
                        MENU));

        // The optional / adaptive button should stop showing.
        mToolbarTablet.hideOptionalButton();
        mToolbarTablet.onMeasure(MeasureSpec.makeMeasureSpec(toolbarWidth, EXACTLY), UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(
                Set.of(
                        PADDING,
                        HOME,
                        BACK,
                        FORWARD,
                        RELOAD,
                        SIGNIN_BUTTON,
                        INCOGNITO_INDICATOR,
                        TAB_SWITCHER,
                        MENU,
                        OMNIBOX_BOOKMARK));

        // The optional / adaptive button should start showing again after being updated.
        updateOptionalButton(
                /* buttonVariant= */ AdaptiveToolbarButtonVariant.SHARE,
                R.string.adaptive_toolbar_button_preference_share);
        mToolbarTablet.onMeasure(MeasureSpec.makeMeasureSpec(toolbarWidth, EXACTLY), UNSPECIFIED);
        assertToolbarComponentsReceivedWidth(
                Set.of(
                        PADDING,
                        HOME,
                        BACK,
                        FORWARD,
                        RELOAD,
                        ADAPTIVE_BUTTON,
                        SIGNIN_BUTTON,
                        INCOGNITO_INDICATOR,
                        TAB_SWITCHER,
                        MENU));
    }

    @SuppressLint("WrongCall")
    @Test
    public void testAreAnyToolbarComponentsMissingForWidth() {
        doReturn(true).when(mReloadButtonCoordinator).hasSpaceToShow();
        assertFalse(mToolbarTablet.areAnyToolbarComponentsMissingForWidth(new int[] {RELOAD}));

        doReturn(false).when(mReloadButtonCoordinator).hasSpaceToShow();
        assertTrue(mToolbarTablet.areAnyToolbarComponentsMissingForWidth(new int[] {RELOAD}));

        doReturn(true).when(mReloadButtonCoordinator).hasSpaceToShow();
        assertFalse(mToolbarTablet.areAnyToolbarComponentsMissingForWidth(new int[] {RELOAD}));
    }

    @Test
    public void testOptionalButtonToolbarWidthConsumer_returnsPartialWidthWhenNoSpace() {
        ToolbarWidthConsumer consumer = mToolbarTablet.getOptionalButtonWidthConsumerForTesting();
        int buttonWidth =
                mToolbarTablet
                        .getContext()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.toolbar_button_width);

        // When available width >= buttonWidth, it returns buttonWidth.
        assertEquals(buttonWidth, consumer.updateVisibility(buttonWidth));
        assertTrue(consumer.hasSpaceToShow());

        // When available width < buttonWidth, it returns availableWidth.
        int availableWidth = buttonWidth - 10;
        assertEquals(availableWidth, consumer.updateVisibility(availableWidth));
        assertFalse(consumer.hasSpaceToShow());
    }

    @Test
    public void testAllocateAvailableToolbarWidth_subtractsControlContainerMargins() {
        updateOptionalButton(
                /* buttonVariant= */ AdaptiveToolbarButtonVariant.SHARE,
                R.string.adaptive_toolbar_button_preference_share);
        MarginLayoutParams params = new MarginLayoutParams(100, 100);
        mToolbarTablet.setLayoutParams(params);
        FrameLayout.LayoutParams params2 = new FrameLayout.LayoutParams(100, 100);
        params2.leftMargin = 200;
        mToolbarTabletLayout.setLayoutParams(params2);

        // Measure with width 500px. With 200px left margin, net available width is 300px.
        mToolbarTablet.onMeasure(MeasureSpec.makeMeasureSpec(500, EXACTLY), UNSPECIFIED);

        // At 300px available width (500 - 200), padding (start/end), menu, and tab switcher receive
        // width, but back button does not (since locationBarMidWidth 200 + buttons exceeds 300).
        assertToolbarComponentsReceivedWidth(Set.of(PADDING, MENU, TAB_SWITCHER));
    }

    @Test
    public void testGlicToolbarWidthConsumer_hidesWhenNoSpace() {
        mToolbarTablet.ensureGlicToolbarWidthConsumer();
        ToolbarWidthConsumer consumer = mToolbarTablet.getGlicIconWidthConsumerForTesting();
        assertNotNull(consumer);

        setToolbarWidth(1200);
        mToolbarTablet.setGlicActionChipVisibility(
                true, ViewUtils.emptyClickListener(), ViewUtils.emptyLongClickListener());
        View glicChip = mToolbarTablet.getGlicActionChipForTesting();
        assertNotNull(glicChip);
        assertEquals(View.VISIBLE, glicChip.getVisibility());

        int chipWidth =
                mToolbarTablet
                        .getContext()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.min_touch_target_size);

        // When available width >= chipWidth, hasSpaceToShow is true, returns chipWidth, chip is
        // VISIBLE.
        assertEquals(chipWidth, consumer.updateVisibility(chipWidth + 10));
        assertTrue(consumer.hasSpaceToShow());
        assertEquals(View.VISIBLE, glicChip.getVisibility());

        // When available width < chipWidth, hasSpaceToShow is false, still returns the available
        // width, and chip is GONE.
        int availableWidth = chipWidth - 10;
        assertEquals(availableWidth, consumer.updateVisibility(availableWidth));
        assertFalse(consumer.hasSpaceToShow());
        assertEquals(View.GONE, glicChip.getVisibility());

        // Re-triggering visibility update while no space is available must keep chip GONE.
        setToolbarWidth(300);
        mToolbarTablet.setGlicActionChipVisibility(
                true, ViewUtils.emptyClickListener(), ViewUtils.emptyLongClickListener());
        assertEquals(View.GONE, glicChip.getVisibility());
    }

    @Test
    public void testGlicTextToolbarWidthConsumer_hidesTextWhenNoSpace() {
        mToolbarTablet.ensureGlicToolbarWidthConsumer();
        ToolbarWidthConsumer iconConsumer = mToolbarTablet.getGlicIconWidthConsumerForTesting();
        ToolbarWidthConsumer textConsumer = mToolbarTablet.getGlicTextWidthConsumerForTesting();
        assertNotNull(iconConsumer);
        assertNotNull(textConsumer);

        setToolbarWidth(1200);
        mToolbarTablet.setGlicActionChipVisibility(
                true, ViewUtils.emptyClickListener(), ViewUtils.emptyLongClickListener());
        View glicChip = mToolbarTablet.getGlicActionChipForTesting();
        View glicText = mToolbarTablet.getGlicTextViewForTesting();
        assertNotNull(glicChip);
        assertNotNull(glicText);
        assertEquals(View.VISIBLE, glicChip.getVisibility());

        int iconWidth =
                mToolbarTablet
                        .getContext()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.min_touch_target_size);

        // Give enough space to the icon consumer first.
        assertEquals(iconWidth, iconConsumer.updateVisibility(iconWidth + 50));
        assertTrue(iconConsumer.hasSpaceToShow());
        assertEquals(View.VISIBLE, glicChip.getVisibility());

        // When available width is large enough for text, text is VISIBLE.
        int textWidth = textConsumer.updateVisibility(1000);
        assertTrue(textWidth > 0);
        assertTrue(textConsumer.hasSpaceToShow());
        assertEquals(View.VISIBLE, glicText.getVisibility());
        assertEquals(View.VISIBLE, glicChip.getVisibility());

        // When available width < textWidth, text is GONE but icon/chip remains VISIBLE.
        int availableWidth = textWidth - 10;
        assertEquals(availableWidth, textConsumer.updateVisibility(availableWidth));
        assertFalse(textConsumer.hasSpaceToShow());
        assertEquals(View.GONE, glicText.getVisibility());
        assertEquals(View.VISIBLE, glicChip.getVisibility());

        // When icon has no space, both icon and text are GONE.
        iconConsumer.updateVisibility(iconWidth - 10);
        assertFalse(iconConsumer.hasSpaceToShow());
        assertEquals(View.GONE, glicChip.getVisibility());
        assertEquals(0, textConsumer.updateVisibility(1000));
        assertFalse(textConsumer.hasSpaceToShow());
        assertEquals(View.GONE, glicText.getVisibility());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testFuseboxState() {
        mToolbarTablet.onAttachedToWindow();
        mToolbarTablet.setIsBottomMostTopControlsLayer(true);
        View fixedHeightBg = mToolbarTablet.findViewById(R.id.toolbar_tablet_fixed_height_bg);
        ColorDrawable backgroundDrawable = (ColorDrawable) mToolbarTablet.getBackground();
        assertEquals(100, mToolbarTablet.getLayoutParams().height);
        assertEquals(View.GONE, fixedHeightBg.getVisibility());
        assertEquals(
                SemanticColorUtils.getDefaultBgColor(mToolbarTablet.getContext()),
                backgroundDrawable.getColor());
        assertEquals(View.VISIBLE, mToolbarHairline.getVisibility());

        mFuseboxStateSupplier.set(FuseboxState.EXPANDED);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        assertEquals(LayoutParams.WRAP_CONTENT, mToolbarTablet.getLayoutParams().height);
        assertEquals(View.VISIBLE, fixedHeightBg.getVisibility());
        assertEquals(Color.TRANSPARENT, backgroundDrawable.getColor());
        assertEquals(View.INVISIBLE, mToolbarHairline.getVisibility());

        mToolbarTablet.setIsBottomMostTopControlsLayer(false);
        assertEquals(View.INVISIBLE, mToolbarHairline.getVisibility());

        mFuseboxStateSupplier.set(FuseboxState.DISABLED);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        assertEquals(View.INVISIBLE, mToolbarHairline.getVisibility());

        mToolbarTablet.setIsBottomMostTopControlsLayer(true);
        assertEquals(View.VISIBLE, mToolbarHairline.getVisibility());
    }

    @Test
    public void testSetGlicActionChipVisibility_ListenersAndVisibility() {
        View.OnClickListener mockClickListener = mock(View.OnClickListener.class);
        View.OnLongClickListener mockLongClickListener = mock(View.OnLongClickListener.class);
        when(mockLongClickListener.onLongClick(any())).thenReturn(true);

        // Show the action chip and set listeners.
        mToolbarTablet.setGlicActionChipVisibility(
                /* visible= */ true, mockClickListener, mockLongClickListener);

        View actionChip = mToolbarTablet.getGlicActionChipView();
        assertNotNull("Glic action chip should be inflated and non-null.", actionChip);
        assertEquals(
                "Glic action chip should be visible.", View.VISIBLE, actionChip.getVisibility());

        // Perform long click and verify longClickListener is called.
        actionChip.performLongClick();
        verify(mockLongClickListener).onLongClick(actionChip);

        // Perform context click (right-click) and verify longClickListener is called again.
        actionChip.performContextClick();
        verify(mockLongClickListener, times(2)).onLongClick(actionChip);

        // Hide the action chip and verify visibility.
        mToolbarTablet.setGlicActionChipVisibility(
                /* visible= */ false, mockClickListener, mockLongClickListener);
        assertEquals("Glic action chip should be hidden.", View.GONE, actionChip.getVisibility());
    }

    @Test
    public void testOnTintChanged_GlicActionChip() {
        var focusedTint =
                ThemeUtils.getThemedToolbarIconTintForActivityState(
                        mToolbarTablet.getContext(),
                        BrandedColorScheme.APP_DEFAULT,
                        /* isActivityFocused= */ true);

        var unfocusedTint =
                ThemeUtils.getThemedToolbarIconTintForActivityState(
                        mToolbarTablet.getContext(),
                        BrandedColorScheme.APP_DEFAULT,
                        /* isActivityFocused= */ false);

        View.OnClickListener mockClickListener = mock(View.OnClickListener.class);
        View.OnLongClickListener mockLongClickListener = mock(View.OnLongClickListener.class);

        // 1. Show the Glic action chip and set initial focused tint.
        mToolbarTablet.setGlicActionChipVisibility(
                /* visible= */ true, mockClickListener, mockLongClickListener);
        ImageView glicChip = mToolbarTablet.findViewById(R.id.glic_icon);
        assertNotNull("Glic icon should be inflated and non-null.", glicChip);

        // Apply focused activity tint first.
        mToolbarTablet.onTintChanged(
                focusedTint,
                focusedTint,
                /* unfocusedAlpha= */ 1.0f,
                BrandedColorScheme.APP_DEFAULT);
        assertEquals(
                "Glic action chip should initially have the focused tint.",
                focusedTint.getDefaultColor(),
                glicChip.getImageTintList().getDefaultColor());

        // 2. Simulate activity losing focus / tint update.
        mToolbarTablet.onTintChanged(
                focusedTint,
                unfocusedTint,
                /* unfocusedAlpha= */ 0.5f,
                BrandedColorScheme.APP_DEFAULT);

        // Verify the Glic action chip receives the unfocused activity tint.
        assertEquals(
                "Glic action chip tint is incorrect when activity is unfocused.",
                unfocusedTint.getDefaultColor(),
                glicChip.getImageTintList().getDefaultColor());
    }

    @Test
    public void testSetGlicPanelIsOpen_updatesTooltipAndContentDescription() {
        View.OnClickListener mockClickListener = mock(View.OnClickListener.class);
        View.OnLongClickListener mockLongClickListener = mock(View.OnLongClickListener.class);

        // Show the Glic action chip.
        mToolbarTablet.setGlicActionChipVisibility(
                /* visible= */ true, mockClickListener, mockLongClickListener);

        View glicChip = mToolbarTablet.getGlicActionChipView();
        assertNotNull("Glic action chip should be inflated and non-null.", glicChip);

        // Verify initial closed state tooltip / content description.
        assertEquals(
                "Initial content description should be default tooltip.",
                mActivity.getString(R.string.glic_tab_strip_button_tooltip),
                glicChip.getContentDescription().toString());

        // Open Glic UI Panel.
        mToolbarTablet.setGlicPanelIsOpen(true);
        assertEquals(
                "Content description should update to close tooltip when panel is open.",
                mActivity.getString(R.string.glic_tab_strip_button_tooltip_close),
                glicChip.getContentDescription().toString());
        assertEquals(
                "Tooltip text should update to close tooltip when panel is open.",
                mActivity.getString(R.string.glic_tab_strip_button_tooltip_close),
                glicChip.getTooltipText());

        // Close Glic UI Panel.
        mToolbarTablet.setGlicPanelIsOpen(false);
        assertEquals(
                "Content description should restore to default tooltip when panel is closed.",
                mActivity.getString(R.string.glic_tab_strip_button_tooltip),
                glicChip.getContentDescription().toString());
        assertEquals(
                "Tooltip text should restore to default tooltip when panel is closed.",
                mActivity.getString(R.string.glic_tab_strip_button_tooltip),
                glicChip.getTooltipText());
    }

    @Test
    public void testSetGlicActionChipVisibility_invokesOnWidthConsumerVisibilityChanged() {
        View.OnClickListener mockClickListener = mock(View.OnClickListener.class);
        View.OnLongClickListener mockLongClickListener = mock(View.OnLongClickListener.class);

        // onWidthConsumerVisibilityChanged() re-allocates width to all width consumers.
        setToolbarWidth(1200);
        clearInvocations(mHomeButtonCoordinator);
        mToolbarTablet.setGlicActionChipVisibility(
                /* visible= */ true, mockClickListener, mockLongClickListener);
        verify(mHomeButtonCoordinator).updateVisibility(anyInt(), anyInt(), anyInt());

        mToolbarTablet.setGlicActionChipVisibility(
                /* visible= */ false, mockClickListener, mockLongClickListener);
        verify(mHomeButtonCoordinator, times(2)).updateVisibility(anyInt(), anyInt(), anyInt());
    }

    @Test
    public void testGetContainerView_reflectsRightMargin() {
        MarginLayoutParams params = new MarginLayoutParams(500, 100);
        params.rightMargin = 120;
        mToolbarTabletLayout.setLayoutParams(params);

        View containerView = mToolbarTablet.getContainerView();
        assertNotNull(containerView);
        assertEquals(mToolbarTabletLayout, containerView);
        assertEquals(120, ((MarginLayoutParams) containerView.getLayoutParams()).rightMargin);
    }

    @SuppressWarnings("DirectInvocationOnMock")
    private void assertToolbarComponentsReceivedWidth(
            @ToolbarComponentId Set<Integer> visibleComponents) {
        int buttonWidth =
                mToolbarTablet
                        .getContext()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.toolbar_button_width);
        int padding =
                mToolbarTablet
                        .getContext()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.tablet_toolbar_start_padding);

        if (visibleComponents.contains(HOME)) {
            verify(mHomeButtonCoordinator).updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        } else {
            verify(mHomeButtonCoordinator, never())
                    .updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        }

        if (visibleComponents.contains(BACK)) {
            verify(mBackButtonCoordinator).updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        } else {
            verify(mBackButtonCoordinator, never())
                    .updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        }

        if (visibleComponents.contains(RELOAD)) {
            verify(mReloadButtonCoordinator).updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        } else {
            verify(mReloadButtonCoordinator, never())
                    .updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        }

        if (visibleComponents.contains(TAB_SWITCHER)) {
            verify(mTabSwitcherButtonCoordinator)
                    .updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        } else {
            verify(mTabSwitcherButtonCoordinator, never())
                    .updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        }

        if (visibleComponents.contains(MENU)) {
            verify(mMenuButtonCoordinator).updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        } else {
            verify(mMenuButtonCoordinator, never())
                    .updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        }

        if (visibleComponents.contains(OMNIBOX_BOOKMARK)) {
            verify(mLocationBarBookmarkButtonWidthConsumer)
                    .updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        } else {
            verify(mLocationBarBookmarkButtonWidthConsumer, never())
                    .updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        }

        if (visibleComponents.contains(OMNIBOX_ZOOM)) {
            verify(mLocationBarZoomButtonWidthConsumer)
                    .updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        } else {
            verify(mLocationBarZoomButtonWidthConsumer, never())
                    .updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        }

        if (visibleComponents.contains(OMNIBOX_INSTALL)) {
            verify(mLocationBarInstallButtonWidthConsumer)
                    .updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        } else {
            verify(mLocationBarInstallButtonWidthConsumer, never())
                    .updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        }

        if (visibleComponents.contains(OMNIBOX_MIC)) {
            verify(mLocationBarMicButtonWidthConsumer)
                    .updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        } else {
            verify(mLocationBarMicButtonWidthConsumer, never())
                    .updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        }

        if (visibleComponents.contains(OMNIBOX_LENS)) {
            verify(mLocationBarLensButtonWidthConsumer)
                    .updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        } else {
            verify(mLocationBarLensButtonWidthConsumer, never())
                    .updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        }

        if (visibleComponents.contains(SIGNIN_BUTTON)) {
            verify(mSigninButtonCoordinator).updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        } else {
            verify(mSigninButtonCoordinator, never())
                    .updateVisibility(geq(buttonWidth), anyInt(), anyInt());
        }

        clearInvocations(
                mHomeButtonCoordinator,
                mBackButtonCoordinator,
                mReloadButtonCoordinator,
                mTabSwitcherButtonCoordinator,
                mMenuButtonCoordinator,
                mLocationBarBookmarkButtonWidthConsumer,
                mLocationBarZoomButtonWidthConsumer,
                mLocationBarInstallButtonWidthConsumer,
                mLocationBarMicButtonWidthConsumer,
                mLocationBarLensButtonWidthConsumer,
                mSigninButtonCoordinator);

        // Replace with a mock when the ForwardButtonCoordinator has its own unit tests.
        assertEquals(
                visibleComponents.contains(FORWARD) ? View.VISIBLE : View.GONE,
                mForwardButtonCoordinator.getButton().getVisibility());

        assertEquals(
                visibleComponents.contains(ADAPTIVE_BUTTON) ? View.VISIBLE : View.GONE,
                mToolbarTablet.getOptionalButtonViewForTesting().getVisibility());

        if (visibleComponents.contains(PADDING)) {
            assertEquals(padding, mToolbarTabletLayout.getPaddingStart());
            assertEquals(padding, mToolbarTabletLayout.getPaddingEnd());
        } else {
            assertEquals(0, mToolbarTabletLayout.getPaddingStart());
            assertEquals(0, mToolbarTabletLayout.getPaddingEnd());
        }
    }

    private void verifyToolbarIconTints(ColorStateList tint, ColorStateList activityFocusTint) {
        assertEquals(
                "Home button tint is incorrect.",
                activityFocusTint.getDefaultColor(),
                mHomeButton.getImageTintList().getDefaultColor());
        assertEquals(
                "Forward button tint is incorrect.",
                activityFocusTint.getDefaultColor(),
                mForwardButton.getImageTintList().getDefaultColor());
        assertEquals(
                "Bookmark button tint is incorrect.",
                tint.getDefaultColor(),
                mBookmarkButton.getImageTintList().getDefaultColor());
        assertEquals(
                "Optional button tint is incorrect.",
                activityFocusTint.getDefaultColor(),
                ((ImageButton) mToolbarTablet.getOptionalButtonViewForTesting())
                        .getImageTintList()
                        .getDefaultColor());
    }

    private void updateOptionalButton(
            @AdaptiveToolbarButtonVariant int buttonVariant, int tooltipTextResId) {
        // Verify reader mode tooltip text is null.
        ButtonSpec buttonSpec =
                new ButtonSpec.Builder(
                                AppCompatResources.getDrawable(mActivity, R.drawable.new_tab_icon),
                                mActivity.getString(R.string.actionbar_share),
                                /* supportsTinting= */ true)
                        .setOnLongClickListener(v -> false)
                        .setButtonVariant(buttonVariant)
                        .setHoverTooltipTextId(tooltipTextResId)
                        .build();

        ButtonDataImpl buttonData =
                new ButtonDataImpl(/* canShow= */ false, /* isEnabled= */ false, buttonSpec);
        mToolbarTablet.updateOptionalButton(buttonData);
    }

    @Test
    public void testDownloadButton_onWidthConsumerVisibilityChanged() {
        mToolbarTablet.setDownloadButtonCoordinatorForTesting(mDownloadButtonCoordinator);

        int locationBarMidWidth = 200;
        int padding =
                mToolbarTablet
                                .getContext()
                                .getResources()
                                .getDimensionPixelSize(R.dimen.tablet_toolbar_start_padding)
                        * 2;
        int buttonWidth =
                mToolbarTablet
                        .getContext()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.toolbar_button_width);

        Runnable onVisibilityChanged = mToolbarTablet::onWidthConsumerVisibilityChanged;

        // When space is constrained, DOWNLOAD_BUTTON is not allocated width.
        setToolbarWidth(padding + 8 * buttonWidth + locationBarMidWidth);
        onVisibilityChanged.run();
        verify(mDownloadButtonCoordinator, never())
                .updateVisibility(geq(buttonWidth), anyInt(), anyInt());

        // When space is available, width re-allocation allocates width to DOWNLOAD_BUTTON.
        setToolbarWidth(padding + 9 * buttonWidth + locationBarMidWidth);
        onVisibilityChanged.run();
        verify(mDownloadButtonCoordinator).updateVisibility(geq(buttonWidth), anyInt(), anyInt());
    }

    @Test
    public void testToolbarResizeRefactor_withDownloadButton() {
        mToolbarTablet.setDownloadButtonCoordinatorForTesting(mDownloadButtonCoordinator);

        int locationBarMidWidth = 200;
        int padding =
                mToolbarTablet
                                .getContext()
                                .getResources()
                                .getDimensionPixelSize(R.dimen.tablet_toolbar_start_padding)
                        * 2;
        int buttonWidth =
                mToolbarTablet
                        .getContext()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.toolbar_button_width);

        // Width accounting: PADDING consumes |padding|, the location bar consumes
        // |locationBarMidWidth|, and each remaining ranked component consumes one |buttonWidth|,
        // except INCOGNITO_INDICATOR which is mocked to consume 3 * |buttonWidth|.
        //
        // With 8 button widths, only the components ranked ahead of DOWNLOAD_BUTTON fit:
        // MENU (1) + TAB_SWITCHER (1) + BACK (1) + INCOGNITO_INDICATOR (3) + ADAPTIVE_BUTTON (1)
        // + SIGNIN_BUTTON (1) = 8, so DOWNLOAD_BUTTON is NOT allocated width.
        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(
                        padding + 8 * buttonWidth + locationBarMidWidth, EXACTLY),
                UNSPECIFIED);
        verify(mDownloadButtonCoordinator, never())
                .updateVisibility(geq(buttonWidth), anyInt(), anyInt());

        // With 9 button widths, the extra |buttonWidth| goes to the next ranked component,
        // DOWNLOAD_BUTTON, so it is allocated width and its visibility is updated.
        mToolbarTablet.onMeasure(
                MeasureSpec.makeMeasureSpec(
                        padding + 9 * buttonWidth + locationBarMidWidth, EXACTLY),
                UNSPECIFIED);
        verify(mDownloadButtonCoordinator).updateVisibility(geq(buttonWidth), anyInt(), anyInt());
    }

    @Test
    public void testUpdateBookmarkButton_togglesAndSkipsRedundantUpdates() {
        ColorStateList normalTint = ColorStateList.valueOf(Color.DKGRAY);
        when(mThemeColorProvider.getTint()).thenReturn(normalTint);
        mToolbarTablet.setToolbarDataProviderForTesting(mToolbarDataProvider);
        mToolbarTablet.setThemeColorProvider(mThemeColorProvider);
        assertNull(mBookmarkButton.getDrawable());
        mToolbarTablet.updateBookmarkButton(/* isBookmarked= */ false, /* editingAllowed= */ true);
        Drawable unbookmarked = mBookmarkButton.getDrawable();
        assertNotNull(unbookmarked);
        assertSame(normalTint, ImageViewCompat.getImageTintList(mBookmarkButton));
        assertEquals(
                mActivity.getString(R.string.accessibility_menu_bookmark),
                mBookmarkButton.getContentDescription());
        assertTrue(mBookmarkButton.isEnabled());

        mBookmarkButton.setContentDescription("sentinel");
        mToolbarTablet.updateBookmarkButton(/* isBookmarked= */ false, /* editingAllowed= */ true);
        assertSame(unbookmarked, mBookmarkButton.getDrawable());
        assertEquals("sentinel", mBookmarkButton.getContentDescription());
        mToolbarTablet.updateBookmarkButton(/* isBookmarked= */ false, /* editingAllowed= */ false);
        assertFalse(mBookmarkButton.isEnabled());
        assertSame(unbookmarked, mBookmarkButton.getDrawable());

        mToolbarTablet.updateBookmarkButton(/* isBookmarked= */ true, /* editingAllowed= */ true);
        Drawable bookmarked = mBookmarkButton.getDrawable();
        assertTrue(mBookmarkButton.isEnabled());
        assertNotSame(unbookmarked, bookmarked);
        assertEquals(
                mActivity.getString(R.string.edit_bookmark),
                mBookmarkButton.getContentDescription());
        assertBookmarkTintColor(R.color.default_icon_color_accent1_tint_list);

        ColorStateList sentinelTint = ColorStateList.valueOf(Color.MAGENTA);
        mBookmarkButton.setContentDescription("sentinel");
        ImageViewCompat.setImageTintList(mBookmarkButton, sentinelTint);
        mToolbarTablet.updateBookmarkButton(/* isBookmarked= */ true, /* editingAllowed= */ true);
        assertSame(bookmarked, mBookmarkButton.getDrawable());
        assertEquals("sentinel", mBookmarkButton.getContentDescription());
        assertSame(sentinelTint, ImageViewCompat.getImageTintList(mBookmarkButton));

        mToolbarTablet.updateBookmarkButton(/* isBookmarked= */ false, /* editingAllowed= */ true);
        assertSame(normalTint, ImageViewCompat.getImageTintList(mBookmarkButton));
        // Returning to bookmarked must re-apply accent tint after the unbookmarked reset.
        mToolbarTablet.updateBookmarkButton(/* isBookmarked= */ true, /* editingAllowed= */ true);
        assertBookmarkTintColor(R.color.default_icon_color_accent1_tint_list);
    }

    @Test
    public void testUpdateBookmarkButton_updatesTintOnIncognitoAndNullTint() {
        ColorStateList normalTint = ColorStateList.valueOf(Color.DKGRAY);
        when(mThemeColorProvider.getTint()).thenReturn(null);
        mToolbarTablet.setToolbarDataProviderForTesting(mToolbarDataProvider);
        mToolbarTablet.setThemeColorProvider(mThemeColorProvider);
        mToolbarTablet.updateBookmarkButton(/* isBookmarked= */ false, /* editingAllowed= */ true);
        Drawable unbookmarked = mBookmarkButton.getDrawable();
        assertNotNull(unbookmarked);
        assertNull(ImageViewCompat.getImageTintList(mBookmarkButton));

        when(mThemeColorProvider.getTint()).thenReturn(normalTint);
        mToolbarTablet.updateBookmarkButton(/* isBookmarked= */ false, /* editingAllowed= */ true);
        assertSame(normalTint, ImageViewCompat.getImageTintList(mBookmarkButton));
        assertSame(unbookmarked, mBookmarkButton.getDrawable());

        mToolbarTablet.updateBookmarkButton(/* isBookmarked= */ true, /* editingAllowed= */ true);
        Drawable bookmarked = mBookmarkButton.getDrawable();
        assertBookmarkTintColor(R.color.default_icon_color_accent1_tint_list);
        when(mToolbarDataProvider.isIncognitoBranded()).thenReturn(true);
        mToolbarTablet.updateBookmarkButton(/* isBookmarked= */ true, /* editingAllowed= */ true);
        assertBookmarkTintColor(R.color.default_icon_color_blue_light);
        assertSame(bookmarked, mBookmarkButton.getDrawable());
    }

    private void assertBookmarkTintColor(int colorRes) {
        assertEquals(
                mActivity.getColorStateList(colorRes).getDefaultColor(),
                ImageViewCompat.getImageTintList(mBookmarkButton).getDefaultColor());
    }

    private void setToolbarWidth(int width) {
        mToolbarTablet.setLeft(0);
        mToolbarTablet.setRight(width);
    }
}
