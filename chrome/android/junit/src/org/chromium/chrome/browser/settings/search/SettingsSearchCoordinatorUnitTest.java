// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.settings.search;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.os.Bundle;
import android.provider.Settings;
import android.transition.Transition;
import android.transition.TransitionManager;
import android.view.Gravity;
import android.view.Menu;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.accessibility.AccessibilityNodeInfo;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.TextView;

import androidx.appcompat.widget.ActionMenuView;
import androidx.appcompat.widget.SearchView;
import androidx.appcompat.widget.Toolbar;
import androidx.fragment.app.Fragment;
import androidx.fragment.app.FragmentActivity;
import androidx.fragment.app.FragmentManager;
import androidx.preference.Preference;
import androidx.preference.PreferenceGroup.PreferencePositionCallback;
import androidx.preference.PreferenceScreen;
import androidx.recyclerview.widget.RecyclerView;
import androidx.slidingpanelayout.widget.SlidingPaneLayout;

import com.google.android.material.appbar.AppBarLayout;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.Implementation;
import org.robolectric.annotation.Implements;
import org.robolectric.shadows.ShadowLooper;
import org.robolectric.util.ReflectionHelpers;

import org.chromium.base.ContextUtils;
import org.chromium.base.Promise;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.settings.MainSettings;
import org.chromium.chrome.browser.settings.MultiColumnSettings;
import org.chromium.chrome.browser.settings.SettingsContainmentHelper;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.ui.default_browser_promo.DefaultBrowserPromoUtils;
import org.chromium.components.browser_ui.settings.ChromeBasePreference;
import org.chromium.components.browser_ui.settings.PreferenceUpdateObserver;
import org.chromium.components.browser_ui.settings.SettingsUtils;
import org.chromium.components.browser_ui.settings.search.PreferenceParser;
import org.chromium.components.browser_ui.settings.search.SettingsIndexData;
import org.chromium.components.browser_ui.widget.containment.ContainerStyle;
import org.chromium.components.browser_ui.widget.containment.ContainmentItemController;
import org.chromium.components.browser_ui.widget.displaystyle.UiConfig;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.signin.AccountManagerFacade;
import org.chromium.components.signin.AccountManagerFacadeProvider;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.sync.SyncService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.accessibility.AccessibilityState;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.LocalizationUtils;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.util.concurrent.TimeUnit;

/** Unit tests for {@link SettingsSearchCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SettingsSearchCoordinatorUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    public static class TestFragmentActivity extends FragmentActivity {
        int mInvalidateOptionsMenuCount;

        @Override
        public void invalidateOptionsMenu() {
            mInvalidateOptionsMenuCount++;
            super.invalidateOptionsMenu();
        }
    }

    private ActivityController<TestFragmentActivity> mActivityController;
    private TestFragmentActivity mActivity;
    private Toolbar mToolbar;
    @Mock private MultiColumnSettings mMultiColumnSettings;
    @Mock private SettingsContainmentHelper mContainmentHelper;
    @Mock private Profile mProfile;
    private @Mock IdentityServicesProvider mIdentityServicesProvider;
    private @Mock IdentityManager mIdentityManager;
    private @Mock SigninManager mSigninManager;
    private @Mock AccountManagerFacade mAccountManagerFacade;
    private @Mock TemplateUrlService mTemplateUrlService;
    private @Mock SyncService mSyncService;
    private @Mock Tracker mTracker;
    private @Mock DefaultBrowserPromoUtils mDefaultBrowserPromoUtils;
    private @Mock ActivityResultTracker mActivityResultTracker;
    private boolean mActivityStarted;
    @Mock private ModalDialogManager mModalDialogManager;

    private SettingsSearchCoordinator mCoordinator;
    private boolean mUseMultiColumn = true;
    private boolean mMultiColumnSettingsDetached;

    @Before
    public void setUp() {
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        UserPrefs.setPrefServiceForTesting(mProfile, PrefService.createForTesting());
        mActivityController = Robolectric.buildActivity(TestFragmentActivity.class).create();
        mActivity = mActivityController.get();
        mActivity.setTheme(R.style.Theme_Chromium_Settings);

        FrameLayout rootView = new FrameLayout(mActivity);
        rootView.setId(R.id.settings_activity);

        AppBarLayout appBarLayout = new AppBarLayout(mActivity);
        appBarLayout.setId(R.id.app_bar_layout);

        // Create a real Toolbar and a title inside it, so that ToolbarUtils.getTitleTextView() can
        // find it and not return null (which would crash in constructor's setFragmentState call).
        mToolbar = new Toolbar(mActivity);
        mToolbar.setId(R.id.action_bar);
        mToolbar.setTitle("Settings");
        TextView titleView = new TextView(mActivity);
        titleView.setText("Settings");
        mToolbar.addView(titleView);
        mToolbar.addView(new ActionMenuView(mActivity));

        appBarLayout.addView(mToolbar);
        rootView.addView(appBarLayout);

        FrameLayout headerPane = new FrameLayout(mActivity);
        headerPane.setId(R.id.preferences_header);
        rootView.addView(headerPane);

        FrameLayout detailPane = new FrameLayout(mActivity);
        detailPane.setId(R.id.preferences_detail);
        rootView.addView(detailPane);

        mActivity.setContentView(rootView);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);

        mCoordinator = createCoordinator(/* shownInTab= */ false);
    }

    private SettingsSearchCoordinator createCoordinator(boolean shownInTab) {
        SettableMonotonicObservableSupplier<ModalDialogManager> modalDialogSupplier =
                ObservableSuppliers.createMonotonic();
        modalDialogSupplier.set(mModalDialogManager);

        return new SettingsSearchCoordinator(
                mActivity,
                mToolbar,
                this::isTwoColumnSettingsVisible,
                mMultiColumnSettings,
                mContainmentHelper,
                mProfile,
                (index) -> {},
                modalDialogSupplier,
                shownInTab);
    }

    /**
     * Mimics {@code SettingsActivity.isTwoColumnSettingsVisible()}, which queries the {@link
     * MultiColumnSettings} fragment and throws if the fragment is no longer attached to a context.
     */
    private boolean isTwoColumnSettingsVisible() {
        if (mMultiColumnSettingsDetached) {
            throw new IllegalStateException(
                    "Fragment MultiColumnSettings not attached to a context.");
        }
        return mUseMultiColumn;
    }

    @After
    public void tearDown() {
        Settings.Global.putFloat(
                ContextUtils.getApplicationContext().getContentResolver(),
                Settings.Global.ANIMATOR_DURATION_SCALE,
                1f);
        AccessibilityState.setDelegateForTesting(null);
        LocalizationUtils.setRtlForTesting(false);
        SettingsIndexDataHolder.resetForTesting();
        RecentSearchQueue.getInstance(mProfile).clear();
        if (mActivityStarted) {
            mActivityController.pause().stop().destroy();
        }
        // Avoid runnable pollution between tests.
        ShadowLooper.idleMainLooper();
    }

    /**
     * Sets up the mock {@link MultiColumnSettings} with a valid child {@link FragmentManager} and
     * {@link SlidingPaneLayout}, and measures/lays out the root view so search UI initialization
     * and width calculations can execute properly.
     */
    private void setUpMultiColumnSettings() {
        FragmentManager childFragmentManager = mActivity.getSupportFragmentManager();
        when(mMultiColumnSettings.getChildFragmentManagerOrNull()).thenReturn(childFragmentManager);

        SlidingPaneLayout slidingPaneLayout = new SlidingPaneLayout(mActivity);
        when(mMultiColumnSettings.getView()).thenReturn(slidingPaneLayout);
        when(mMultiColumnSettings.requireView()).thenReturn(slidingPaneLayout);
        when(mMultiColumnSettings.getSlidingPaneLayout()).thenReturn(slidingPaneLayout);
        when(mMultiColumnSettings.getSlidingPaneLayoutOrNull()).thenReturn(slidingPaneLayout);
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);

        View rootView = mActivity.findViewById(R.id.settings_activity);
        int widthSpec = View.MeasureSpec.makeMeasureSpec(1000, View.MeasureSpec.EXACTLY);
        int heightSpec = View.MeasureSpec.makeMeasureSpec(600, View.MeasureSpec.EXACTLY);
        rootView.measure(widthSpec, heightSpec);
        rootView.layout(0, 0, 1000, 600);
    }

    @Test
    public void
            testDisableBackgroundTalkbackNavigation_whenMultiColumnSettingsNotAdded_doesNotCrash() {
        // Mock multiColumnSettings to return null (not attached).
        when(mMultiColumnSettings.getChildFragmentManagerOrNull()).thenReturn(null);

        // This call should not crash even if the fragment manager is null.
        mCoordinator.disableBackgroundTalkbackNavigation();
    }

    @Test
    public void testAccessibilityStateChanged_whenMultiColumnSettingsAdded_doesNotCrash() {
        // Mock multiColumnSettings to be attached and return a child fragment manager.
        FragmentManager childFragmentManager = mock(FragmentManager.class);
        when(mMultiColumnSettings.getChildFragmentManagerOrNull()).thenReturn(childFragmentManager);
        when(childFragmentManager.isStateSaved()).thenReturn(false);

        var state =
                new AccessibilityState.State(
                        /* isComplexUserInteractionServiceEnabled= */ false,
                        /* isTouchExplorationEnabled= */ false,
                        /* isPerformGesturesEnabled= */ false,
                        /* isAnyAccessibilityServiceEnabled= */ false,
                        /* isAccessibilityToolPresent= */ false,
                        /* isTextShowPasswordEnabled= */ false,
                        /* isOnlyAutofillRunning= */ false,
                        /* isOnlyPasswordManagersEnabled= */ false,
                        /* isKnownScreenReaderEnabled= */ false,
                        /* isSamsungTalkBackEnabled= */ false);

        // This call should not crash.
        mCoordinator.onAccessibilityStateChanged(state, state);
    }

    @Test
    public void testAccessibilityStateChanged_whenNotIndexed_skipsReindexing() {
        FragmentManager childFragmentManager = mock(FragmentManager.class);
        when(mMultiColumnSettings.getChildFragmentManagerOrNull()).thenReturn(childFragmentManager);
        when(childFragmentManager.isStateSaved()).thenReturn(false);

        var oldState =
                new AccessibilityState.State(
                        /* isComplexUserInteractionServiceEnabled= */ false,
                        /* isTouchExplorationEnabled= */ false,
                        /* isPerformGesturesEnabled= */ false,
                        /* isAnyAccessibilityServiceEnabled= */ false,
                        /* isAccessibilityToolPresent= */ false,
                        /* isTextShowPasswordEnabled= */ false,
                        /* isOnlyAutofillRunning= */ false,
                        /* isOnlyPasswordManagersEnabled= */ false,
                        /* isKnownScreenReaderEnabled= */ false,
                        /* isSamsungTalkBackEnabled= */ false);
        var newState =
                new AccessibilityState.State(
                        /* isComplexUserInteractionServiceEnabled= */ false,
                        /* isTouchExplorationEnabled= */ true,
                        /* isPerformGesturesEnabled= */ false,
                        /* isAnyAccessibilityServiceEnabled= */ true,
                        /* isAccessibilityToolPresent= */ false,
                        /* isTextShowPasswordEnabled= */ false,
                        /* isOnlyAutofillRunning= */ false,
                        /* isOnlyPasswordManagersEnabled= */ false,
                        /* isKnownScreenReaderEnabled= */ false,
                        /* isSamsungTalkBackEnabled= */ false);

        // Index has not been built yet, so accessibility changes must not trigger indexing.
        mCoordinator.onAccessibilityStateChanged(oldState, newState);
        assertTrue(SettingsIndexDataHolder.getForProfile(mProfile).needsIndexing());
    }

    @Test
    public void testOnHeaderLayoutUpdated_whenSearchBoxNotInitialized_doesNotCrash() {
        // Calling onHeaderLayoutUpdated before search box is inflated should return cleanly without
        // crashing.
        mCoordinator.onHeaderLayoutUpdated();
    }

    @Test
    public void testOnHeaderLayoutUpdated_switchesToSingleColumnMode() {
        FragmentManager childFragmentManager = mock(FragmentManager.class);
        when(mMultiColumnSettings.getChildFragmentManagerOrNull()).thenReturn(childFragmentManager);

        SlidingPaneLayout slidingPaneLayout = new SlidingPaneLayout(mActivity);
        when(mMultiColumnSettings.getView()).thenReturn(slidingPaneLayout);
        when(mMultiColumnSettings.requireView()).thenReturn(slidingPaneLayout);
        when(mMultiColumnSettings.getSlidingPaneLayout()).thenReturn(slidingPaneLayout);
        when(mMultiColumnSettings.getSlidingPaneLayoutOrNull()).thenReturn(slidingPaneLayout);
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);

        // Start in multi-column mode.
        mUseMultiColumn = true;
        mCoordinator.initializeSearchUi(null);

        View searchBox = mActivity.findViewById(R.id.search_box);
        assertNotNull(searchBox);
        assertEquals(mToolbar, searchBox.getParent());

        // Switch to single-column mode and notify via onHeaderLayoutUpdated().
        mUseMultiColumn = false;
        mCoordinator.onHeaderLayoutUpdated();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        View appBarLayout = mActivity.findViewById(R.id.app_bar_layout);
        assertEquals(appBarLayout, searchBox.getParent());
    }

    @Test
    public void testEmptyFragmentClear_whenViewsDetached_doesNotCrash() {
        EmptyFragment emptyFragment = new EmptyFragment();
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(emptyFragment, "empty")
                .commitNow();
        // Clear when R.id.empty_state_icon is not present in Activity view hierarchy.
        emptyFragment.clear();
    }

    @Test
    public void testSingleColumnSearchUiWidth_updatesOnAppBarLayoutResized() {
        FragmentManager childFragmentManager = mock(FragmentManager.class);
        when(mMultiColumnSettings.getChildFragmentManagerOrNull()).thenReturn(childFragmentManager);

        SlidingPaneLayout slidingPaneLayout = new SlidingPaneLayout(mActivity);
        when(mMultiColumnSettings.getView()).thenReturn(slidingPaneLayout);
        when(mMultiColumnSettings.requireView()).thenReturn(slidingPaneLayout);
        when(mMultiColumnSettings.getSlidingPaneLayout()).thenReturn(slidingPaneLayout);
        when(mMultiColumnSettings.getSlidingPaneLayoutOrNull()).thenReturn(slidingPaneLayout);
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);

        // Start in single-column mode.
        mUseMultiColumn = false;
        mCoordinator.initializeSearchUi(null);

        View appBarLayout = mActivity.findViewById(R.id.app_bar_layout);
        assertNotNull(appBarLayout);
        View searchBox = mActivity.findViewById(R.id.search_box);
        assertNotNull(searchBox);

        int minPadding =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.settings_wide_display_min_padding);

        View rootView = mActivity.findViewById(R.id.settings_activity);
        assertNotNull(rootView);

        // Start with medium width.
        int widthSpec = View.MeasureSpec.makeMeasureSpec(400, View.MeasureSpec.EXACTLY);
        int heightSpec = View.MeasureSpec.makeMeasureSpec(100, View.MeasureSpec.EXACTLY);
        rootView.measure(widthSpec, heightSpec);
        rootView.layout(0, 0, 400, 100);
        ShadowLooper.idleMainLooper();

        // Verify search box has correct initial layout.
        var lp = (ViewGroup.MarginLayoutParams) searchBox.getLayoutParams();
        assertEquals(minPadding, lp.getMarginStart());
        assertEquals(minPadding, lp.getMarginEnd());
        assertEquals(ViewGroup.LayoutParams.MATCH_PARENT, lp.width);

        // Simulate available width shrinking (e.g. side panel opening) to 300px.
        widthSpec = View.MeasureSpec.makeMeasureSpec(300, View.MeasureSpec.EXACTLY);
        rootView.measure(widthSpec, heightSpec);
        rootView.layout(0, 0, 300, 100);
        ShadowLooper.idleMainLooper();

        // Search box width should adjust to the narrower container width while maintaining
        // standard min padding on narrow screens.
        lp = (ViewGroup.MarginLayoutParams) searchBox.getLayoutParams();
        assertEquals(minPadding, lp.getMarginStart());
        assertEquals(minPadding, lp.getMarginEnd());
        assertEquals(ViewGroup.LayoutParams.MATCH_PARENT, lp.width);

        // Simulate expanding to a wide display (e.g. 1000px).
        widthSpec = View.MeasureSpec.makeMeasureSpec(1000, View.MeasureSpec.EXACTLY);
        rootView.measure(widthSpec, heightSpec);
        rootView.layout(0, 0, 1000, 100);
        ShadowLooper.idleMainLooper();

        // Search box width should adjust to the wider container width with appropriate
        // margins.
        int itemMargin =
                mActivity.getResources().getDimensionPixelSize(R.dimen.settings_item_margin);
        int expectedMargin = (1000 - UiConfig.WIDE_DISPLAY_STYLE_MIN_WIDTH_DP) / 2 + itemMargin;
        lp = (ViewGroup.MarginLayoutParams) searchBox.getLayoutParams();
        assertEquals(expectedMargin, lp.getMarginStart());
        assertEquals(expectedMargin, lp.getMarginEnd());
        assertEquals(ViewGroup.LayoutParams.MATCH_PARENT, lp.width);
    }

    @Test
    @EnableFeatures({ChromeFeatureList.SETTINGS_IN_TAB})
    @Config(qualifiers = "w800dp-h1280dp")
    public void testSingleColumnSearchUiWidth_withSettingsInTab_accountsForToolbarPadding() {
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        mCoordinator = createCoordinator(/* shownInTab= */ true);

        // Give toolbar padding, insets, and an initial non-zero end margin.
        mToolbar.setPaddingRelative(16, 0, 16, 0);
        mToolbar.setContentInsetsRelative(16, 16);
        var toolbarLp = (ViewGroup.MarginLayoutParams) mToolbar.getLayoutParams();
        toolbarLp.setMarginEnd(24);
        mToolbar.setLayoutParams(toolbarLp);

        mCoordinator.initializeSearchUi(null);

        // Simulate tablet in portrait (800dp width < 840dp multi-column threshold).
        int rootWidth = 800;
        int rootHeight = 100;
        View rootView = mActivity.findViewById(R.id.settings_activity);
        assertNotNull(rootView);
        int widthSpec = View.MeasureSpec.makeMeasureSpec(rootWidth, View.MeasureSpec.EXACTLY);
        int heightSpec = View.MeasureSpec.makeMeasureSpec(rootHeight, View.MeasureSpec.EXACTLY);
        rootView.measure(widthSpec, heightSpec);
        rootView.layout(0, 0, rootWidth, rootHeight);
        ShadowLooper.idleMainLooper();

        View searchBox = mActivity.findViewById(R.id.search_box);
        assertNotNull(searchBox);
        View query = mActivity.findViewById(R.id.search_query_container);
        assertNotNull(query);

        // Toolbar margins should be reset to 0 in single-column mode.
        toolbarLp = (ViewGroup.MarginLayoutParams) mToolbar.getLayoutParams();
        assertEquals(0, toolbarLp.getMarginStart());
        assertEquals(0, toolbarLp.getMarginEnd());

        int itemMargin =
                mActivity.getResources().getDimensionPixelSize(R.dimen.settings_item_margin);
        int expectedMargin =
                (rootWidth - UiConfig.WIDE_DISPLAY_STYLE_MIN_WIDTH_DP) / 2 + itemMargin;

        var searchBoxLp = (ViewGroup.MarginLayoutParams) searchBox.getLayoutParams();
        assertEquals(expectedMargin, searchBoxLp.getMarginStart());
        assertEquals(expectedMargin, searchBoxLp.getMarginEnd());

        int endPadding = Math.max(mToolbar.getPaddingEnd(), mToolbar.getContentInsetEnd());
        var queryLp = (ViewGroup.MarginLayoutParams) query.getLayoutParams();
        assertEquals(expectedMargin - mToolbar.getPaddingStart(), queryLp.getMarginStart());
        assertEquals(expectedMargin - endPadding, queryLp.getMarginEnd());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.SETTINGS_IN_TAB})
    @Config(qualifiers = "sw600dp-w500dp-h1000dp")
    public void testSingleColumnSearchUiWidth_withSettingsInTab_narrowScreen_includesItemMargin() {
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        mCoordinator = createCoordinator(/* shownInTab= */ true);

        mToolbar.setPaddingRelative(16, 0, 16, 0);
        mToolbar.setContentInsetsRelative(16, 16);

        mCoordinator.initializeSearchUi(null);

        // Simulate narrow screen/multiwindow (500dp <= 632dp threshold).
        int rootWidth = 500;
        int rootHeight = 100;
        View rootView = mActivity.findViewById(R.id.settings_activity);
        assertNotNull(rootView);
        int widthSpec = View.MeasureSpec.makeMeasureSpec(rootWidth, View.MeasureSpec.EXACTLY);
        int heightSpec = View.MeasureSpec.makeMeasureSpec(rootHeight, View.MeasureSpec.EXACTLY);
        rootView.measure(widthSpec, heightSpec);
        rootView.layout(0, 0, rootWidth, rootHeight);
        ShadowLooper.idleMainLooper();

        // Verify search box and query container are created.
        View searchBox = mActivity.findViewById(R.id.search_box);
        assertNotNull(searchBox);
        View query = mActivity.findViewById(R.id.search_query_container);
        assertNotNull(query);

        // Verify search box margins include itemMargin in SettingsInTab on narrow screens.
        int minWidePadding =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.settings_wide_display_min_padding);
        int itemMargin =
                mActivity.getResources().getDimensionPixelSize(R.dimen.settings_item_margin);
        int expectedMargin = minWidePadding + itemMargin;

        var searchBoxLp = (ViewGroup.MarginLayoutParams) searchBox.getLayoutParams();
        assertEquals(expectedMargin, searchBoxLp.getMarginStart());
        assertEquals(expectedMargin, searchBoxLp.getMarginEnd());

        // Verify search query container margins account for toolbar padding and content insets.
        int endPadding = Math.max(mToolbar.getPaddingEnd(), mToolbar.getContentInsetEnd());
        var queryLp = (ViewGroup.MarginLayoutParams) query.getLayoutParams();
        assertEquals(expectedMargin - mToolbar.getPaddingStart(), queryLp.getMarginStart());
        assertEquals(expectedMargin - endPadding, queryLp.getMarginEnd());
    }

    @Test
    @Config(qualifiers = "w800dp-h1280dp")
    public void testSingleColumnSearchUiWidth_withoutSettingsInTab_accountsForToolbarPadding() {
        setUpMultiColumnSettings();
        mUseMultiColumn = false;

        // Give toolbar padding, insets, and an initial non-zero end margin.
        mToolbar.setPaddingRelative(16, 0, 16, 0);
        mToolbar.setContentInsetsRelative(16, 16);
        var toolbarLp = (ViewGroup.MarginLayoutParams) mToolbar.getLayoutParams();
        toolbarLp.setMarginEnd(24);
        mToolbar.setLayoutParams(toolbarLp);

        mCoordinator.initializeSearchUi(null);

        // Simulate tablet in portrait (800dp width < 840dp multi-column threshold).
        int rootWidth = 800;
        int rootHeight = 100;
        View rootView = mActivity.findViewById(R.id.settings_activity);
        assertNotNull(rootView);
        int widthSpec = View.MeasureSpec.makeMeasureSpec(rootWidth, View.MeasureSpec.EXACTLY);
        int heightSpec = View.MeasureSpec.makeMeasureSpec(rootHeight, View.MeasureSpec.EXACTLY);
        rootView.measure(widthSpec, heightSpec);
        rootView.layout(0, 0, rootWidth, rootHeight);
        ShadowLooper.idleMainLooper();

        // Verify search box and query container are created.
        View searchBox = mActivity.findViewById(R.id.search_box);
        assertNotNull(searchBox);
        View query = mActivity.findViewById(R.id.search_query_container);
        assertNotNull(query);

        // Toolbar margins should be reset to 0 in single-column mode.
        toolbarLp = (ViewGroup.MarginLayoutParams) mToolbar.getLayoutParams();
        assertEquals(0, toolbarLp.getMarginStart());
        assertEquals(0, toolbarLp.getMarginEnd());

        // Verify search box margins match expected wide screen single-column margins.
        int itemMargin =
                mActivity.getResources().getDimensionPixelSize(R.dimen.settings_item_margin);
        int expectedMargin =
                (rootWidth - UiConfig.WIDE_DISPLAY_STYLE_MIN_WIDTH_DP) / 2 + itemMargin;

        var searchBoxLp = (ViewGroup.MarginLayoutParams) searchBox.getLayoutParams();
        assertEquals(expectedMargin, searchBoxLp.getMarginStart());
        assertEquals(expectedMargin, searchBoxLp.getMarginEnd());

        // Verify search query container margins account for toolbar padding and content insets.
        int endPadding = Math.max(mToolbar.getPaddingEnd(), mToolbar.getContentInsetEnd());
        var queryLp = (ViewGroup.MarginLayoutParams) query.getLayoutParams();
        assertEquals(expectedMargin - mToolbar.getPaddingStart(), queryLp.getMarginStart());
        assertEquals(expectedMargin - endPadding, queryLp.getMarginEnd());
    }

    @Test
    @Config(qualifiers = "w800dp-h1280dp")
    public void testSingleColumnSearchUiWidth_inRtl_withMenuIcon_adjustsEndMargin() {
        // Enable RTL layout direction.
        LocalizationUtils.setRtlForTesting(true);
        setUpMultiColumnSettings();
        mUseMultiColumn = false;

        // Configure toolbar padding and content insets.
        mToolbar.setPaddingRelative(16, 0, 16, 0);
        mToolbar.setContentInsetsRelative(16, 16);

        // Find the ActionMenuView on toolbar and simulate a visible menu icon (e.g. 3-dot help
        // menu in standalone SettingsActivity).
        ActionMenuView menuView = null;
        for (int i = 0; i < mToolbar.getChildCount(); i++) {
            View child = mToolbar.getChildAt(i);
            if (child instanceof ActionMenuView) {
                menuView = (ActionMenuView) child;
                break;
            }
        }
        assertNotNull(menuView);
        int menuWidth = 96;
        menuView.setVisibility(View.VISIBLE);

        mCoordinator.initializeSearchUi(null);

        // Simulate tablet in portrait (800dp width < 840dp multi-column threshold).
        int rootWidth = 800;
        int rootHeight = 100;
        View rootView = mActivity.findViewById(R.id.settings_activity);
        assertNotNull(rootView);
        int widthSpec = View.MeasureSpec.makeMeasureSpec(rootWidth, View.MeasureSpec.EXACTLY);
        int heightSpec = View.MeasureSpec.makeMeasureSpec(rootHeight, View.MeasureSpec.EXACTLY);
        rootView.measure(widthSpec, heightSpec);
        rootView.layout(0, 0, rootWidth, rootHeight);
        ShadowLooper.idleMainLooper();

        // Layout the menu view with the simulated width and update search UI width.
        menuView.layout(0, 0, menuWidth, 48);
        mCoordinator.updateSingleColumnSearchUiWidth();

        View query = mActivity.findViewById(R.id.search_query_container);
        assertNotNull(query);

        // In RTL, start is right and end is left. The menu icon is on the left (end).
        // Therefore, the menu offset (menuWidth - itemMargin) decreases startMargin and
        // increases endMargin to shift the UI away from the menu.
        int itemMargin =
                mActivity.getResources().getDimensionPixelSize(R.dimen.settings_item_margin);
        int expectedMargin =
                (rootWidth - UiConfig.WIDE_DISPLAY_STYLE_MIN_WIDTH_DP) / 2 + itemMargin;
        int menuOffset = menuWidth - itemMargin;
        int expectedStartMargin = expectedMargin - menuOffset - mToolbar.getPaddingStart();
        int endPadding = Math.max(mToolbar.getPaddingEnd(), mToolbar.getContentInsetEnd());
        int expectedEndMargin = expectedMargin + menuOffset - endPadding;

        // Verify query container margins are adjusted properly for RTL.
        var queryLp = (ViewGroup.MarginLayoutParams) query.getLayoutParams();
        assertEquals(expectedStartMargin, queryLp.getMarginStart());
        assertEquals(expectedEndMargin, queryLp.getMarginEnd());
    }

    private ActionMenuView getActionMenuView() {
        for (int i = 0; i < mToolbar.getChildCount(); i++) {
            View child = mToolbar.getChildAt(i);
            if (child instanceof ActionMenuView) {
                return (ActionMenuView) child;
            }
        }
        throw new AssertionError("ActionMenuView not found in toolbar");
    }

    @Test
    @EnableFeatures({ChromeFeatureList.SETTINGS_IN_TAB})
    @Config(qualifiers = "w800dp-h1280dp")
    public void testUpdateOptionsMenuVisibility_withSettingsInTab_withMenuItems_showsMenu() {
        mCoordinator = createCoordinator(/* shownInTab= */ true);
        mToolbar.getMenu().add(Menu.NONE, R.id.delete_menu_id, Menu.NONE, "Delete");
        mCoordinator.updateOptionsMenuVisibility();
        ShadowLooper.idleMainLooper();

        assertEquals(View.VISIBLE, getActionMenuView().getVisibility());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.SETTINGS_IN_TAB})
    @Config(qualifiers = "w800dp-h1280dp")
    public void testUpdateOptionsMenuVisibility_withSettingsInTab_withoutMenuItems_hidesMenu() {
        mCoordinator = createCoordinator(/* shownInTab= */ true);
        mToolbar.getMenu().clear();
        mCoordinator.updateOptionsMenuVisibility();
        ShadowLooper.idleMainLooper();

        assertEquals(View.GONE, getActionMenuView().getVisibility());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.SETTINGS_IN_TAB})
    @Config(qualifiers = "w800dp-h1280dp")
    public void testUpdateOptionsMenuVisibility_withSettingsInTab_inSearchState_hidesMenu() {
        mCoordinator = createCoordinator(/* shownInTab= */ true);
        mToolbar.getMenu().add(Menu.NONE, R.id.delete_menu_id, Menu.NONE, "Delete");
        mCoordinator.setFragmentState(SettingsSearchCoordinator.FS_SEARCH);
        mCoordinator.updateOptionsMenuVisibility();
        ShadowLooper.idleMainLooper();

        assertEquals(View.GONE, getActionMenuView().getVisibility());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.SETTINGS_IN_TAB})
    @Config(qualifiers = "w800dp-h1280dp")
    public void testUpdateOptionsMenuVisibility_withSettingsInTab_inResultsState_showsDeleteMenu() {
        mCoordinator = createCoordinator(/* shownInTab= */ true);
        mToolbar.getMenu().add(Menu.NONE, R.id.delete_menu_id, Menu.NONE, "Delete");
        mCoordinator.setFragmentState(SettingsSearchCoordinator.FS_RESULTS);
        mCoordinator.updateOptionsMenuVisibility();
        ShadowLooper.idleMainLooper();

        assertEquals(View.VISIBLE, getActionMenuView().getVisibility());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.SETTINGS_IN_TAB})
    @Config(qualifiers = "w800dp-h1280dp")
    public void
            testUpdateOptionsMenuVisibility_withSettingsInTab_inResultsState_withoutMenuItems_hidesMenu() {
        mCoordinator = createCoordinator(/* shownInTab= */ true);
        mToolbar.getMenu().clear();
        mCoordinator.setFragmentState(SettingsSearchCoordinator.FS_RESULTS);
        mCoordinator.updateOptionsMenuVisibility();
        ShadowLooper.idleMainLooper();

        assertEquals(View.GONE, getActionMenuView().getVisibility());
    }

    @Test
    public void testUpdateOptionsMenuVisibility_withoutSettingsInTab_showsMenu() {
        mToolbar.getMenu().clear();
        mCoordinator.setFragmentState(SettingsSearchCoordinator.FS_SETTINGS);
        mCoordinator.updateOptionsMenuVisibility();
        ShadowLooper.idleMainLooper();

        assertEquals(View.VISIBLE, getActionMenuView().getVisibility());
    }

    @Test
    public void
            testUpdateOptionsMenuVisibility_withoutSettingsInTab_inResultsState_withMenuItems_showsMenu() {
        mToolbar.getMenu().clear();
        mToolbar.getMenu().add(Menu.NONE, R.id.delete_menu_id, Menu.NONE, "Delete");
        mCoordinator.setFragmentState(SettingsSearchCoordinator.FS_RESULTS);
        mCoordinator.updateOptionsMenuVisibility();
        ShadowLooper.idleMainLooper();

        assertEquals(View.VISIBLE, getActionMenuView().getVisibility());
    }

    @Test
    public void
            testUpdateOptionsMenuVisibility_withoutSettingsInTab_inResultsState_withoutMenuItems_hidesMenu() {
        mToolbar.getMenu().clear();
        mCoordinator.setFragmentState(SettingsSearchCoordinator.FS_RESULTS);
        mCoordinator.updateOptionsMenuVisibility();
        ShadowLooper.idleMainLooper();

        assertEquals(View.GONE, getActionMenuView().getVisibility());
    }

    @Test
    public void
            testUpdateOptionsMenuVisibility_withoutSettingsInTab_inSearchState_withMenuItems_hidesMenu() {
        mToolbar.getMenu().clear();
        mToolbar.getMenu().add(Menu.NONE, R.id.delete_menu_id, Menu.NONE, "Delete");
        getActionMenuView().addView(new SearchView(mActivity));
        mCoordinator.setFragmentState(SettingsSearchCoordinator.FS_SEARCH);
        mCoordinator.updateOptionsMenuVisibility();
        ShadowLooper.idleMainLooper();

        assertEquals(View.GONE, getActionMenuView().getVisibility());
    }

    @Test
    public void testEnterAndExitSearchState_notShownInTab_invalidatesOptionsMenu() {
        SettingsIndexDataHolder.getForProfile(mProfile).resetNeedsIndexing();
        setUpMultiColumnSettings();
        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        mActivity.mInvalidateOptionsMenuCount = 0;
        mCoordinator.enterSearchState(/* isRestored= */ false);
        assertEquals(1, mActivity.mInvalidateOptionsMenuCount);

        mCoordinator.exitSearchState();
        assertEquals(2, mActivity.mInvalidateOptionsMenuCount);
    }

    @Test
    public void testEnterAndExitSearchState_shownInTab_doesNotInvalidateOptionsMenu() {
        SettingsIndexDataHolder.getForProfile(mProfile).resetNeedsIndexing();
        setUpMultiColumnSettings();
        mCoordinator = createCoordinator(/* shownInTab= */ true);
        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        mActivity.mInvalidateOptionsMenuCount = 0;
        mCoordinator.enterSearchState(/* isRestored= */ false);
        assertEquals(0, mActivity.mInvalidateOptionsMenuCount);

        mCoordinator.exitSearchState();
        assertEquals(0, mActivity.mInvalidateOptionsMenuCount);
    }

    /** Regression test for https://crbug.com/545872336. */
    @Test
    public void testUpdateOptionsMenuVisibility_whenDestroyed_doesNotCrash() {
        mUseMultiColumn = false;
        mCoordinator.updateOptionsMenuVisibility();

        // Destroy the coordinator before the posted Runnable executes on the Looper (e.g. during
        // theme change / Activity recreation).
        mCoordinator.destroy();

        // Flush the looper. The posted task should exit early without calling isLayoutOpen(),
        // which could cause a crash due to MultiColumnSettings not yet having a view.
        ShadowLooper.idleMainLooper();

        verify(mMultiColumnSettings, never()).isLayoutOpen();
    }

    /** Regression test for https://crbug.com/545907093. */
    @Test
    public void testOnConfigurationChangedInternal_whenDestroyed_doesNotCrash() {
        // Switch to single-column mode and trigger configuration change handling.
        mUseMultiColumn = false;
        mCoordinator.onConfigurationChangedInternal();

        // Destroy the coordinator before the posted Runnable executes on the Looper (for example,
        // language switch / Activity recreation).
        mCoordinator.destroy();

        // Flush the looper. The posted task should exit early without crashing on methods that
        // require views that are no longer present.
        ShadowLooper.idleMainLooper();
    }

    /**
     * Regression test for crbug.com/561275965: A theme change destroys the activity and detaches
     * its fragments, but the old view hierarchy can still run a layout pass which notifies the
     * layout listener registered by onConfigurationChanged().
     */
    @Test
    public void testOnConfigurationChanged_layoutAfterDestroy_doesNotQueryDetachedFragment() {
        setUpMultiColumnSettings();
        mCoordinator.initializeSearchUi(null);

        // The settings content view is observed for the layout pass following the config change.
        FrameLayout contentView = new FrameLayout(mActivity);
        contentView.setId(R.id.settings_content);
        ((ViewGroup) mActivity.findViewById(R.id.settings_activity)).addView(contentView);

        mCoordinator.onConfigurationChanged(mActivity.getResources().getConfiguration());

        // The activity is destroyed and its fragments are detached before the layout pass runs.
        mCoordinator.destroy();
        mMultiColumnSettingsDetached = true;

        contentView.getViewTreeObserver().dispatchOnGlobalLayout();
        ShadowLooper.idleMainLooper();
    }

    @Test
    public void testShouldShowNavigationIcon_multiColumn() {
        mCoordinator.setUseMultiColumnForTesting(true);

        // In multi-column mode, navigation icon should always be shown regardless of state.
        mCoordinator.setFragmentState(SettingsSearchCoordinator.FS_SETTINGS);
        assertTrue(mCoordinator.shouldShowNavigationIcon());

        mCoordinator.setFragmentState(SettingsSearchCoordinator.FS_SEARCH);
        assertTrue(mCoordinator.shouldShowNavigationIcon());

        mCoordinator.setFragmentState(SettingsSearchCoordinator.FS_RESULTS);
        assertTrue(mCoordinator.shouldShowNavigationIcon());
    }

    @Test
    public void testShouldShowNavigationIcon_singleColumn() {
        mCoordinator.setUseMultiColumnForTesting(false);

        // In default state (FS_SETTINGS), navigation icon should be shown.
        mCoordinator.setFragmentState(SettingsSearchCoordinator.FS_SETTINGS);
        assertTrue(mCoordinator.shouldShowNavigationIcon());

        // In search state (FS_SEARCH), navigation icon should be hidden.
        mCoordinator.setFragmentState(SettingsSearchCoordinator.FS_SEARCH);
        assertFalse(mCoordinator.shouldShowNavigationIcon());

        // In results state (FS_RESULTS), navigation icon should be shown (as a back button).
        mCoordinator.setFragmentState(SettingsSearchCoordinator.FS_RESULTS);
        assertTrue(mCoordinator.shouldShowNavigationIcon());
    }

    @Test
    public void testInitializeSearchUi_whenShownInTab_setsSearchBoxFocusable() {
        setUpMultiColumnSettings();
        mCoordinator = createCoordinator(/* shownInTab= */ true);
        mCoordinator.initializeSearchUi(null);

        View searchBox = mActivity.findViewById(R.id.search_box);
        assertNotNull(searchBox);
        assertTrue(searchBox.isFocusable());
        assertTrue(searchBox.isFocusableInTouchMode());
    }

    @Test
    public void testInitializeSearchUi_whenNotShownInTab_doesNotSetSearchBoxFocusable() {
        setUpMultiColumnSettings();
        mCoordinator.initializeSearchUi(null);

        View searchBox = mActivity.findViewById(R.id.search_box);
        assertNotNull(searchBox);
        assertFalse(searchBox.isFocusableInTouchMode());
    }

    @Test
    public void testOnSlideStateUpdated_singleColumn_updatesSearchBoxVisibility() {
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);
        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        View searchBox = mActivity.findViewById(R.id.search_box);
        assertNotNull(searchBox);
        assertEquals(View.VISIBLE, searchBox.getVisibility());

        // Detail pane opens.
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(true);
        mCoordinator.onSlideStateUpdated(MultiColumnSettings.SlideState.OPENED);
        assertEquals(View.GONE, searchBox.getVisibility());

        // Detail pane closes.
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);
        mCoordinator.onSlideStateUpdated(MultiColumnSettings.SlideState.CLOSED);
        assertEquals(View.VISIBLE, searchBox.getVisibility());
    }

    @Test
    public void testOnHeaderLayoutUpdated_singleColumn_updatesSearchBoxVisibility() {
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(true);
        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        View searchBox = mActivity.findViewById(R.id.search_box);
        assertNotNull(searchBox);
        assertEquals(View.GONE, searchBox.getVisibility());

        // Header layout updated when showing main settings.
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);
        mCoordinator.onHeaderLayoutUpdated();
        assertEquals(View.VISIBLE, searchBox.getVisibility());
    }

    @Test
    public void testOnSlideStateUpdated_whenColumnModeCacheIsStale_showsSearchBox() {
        setUpMultiColumnSettings();
        // Start in single-column mode with the detail pane open (isLayoutOpen() == true). Because
        // the detail pane covers main settings, initializeSearchUi() hides the search box.
        mUseMultiColumn = false;
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(true);
        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        // The search box is hidden.
        View searchBox = mActivity.findViewById(R.id.search_box);
        assertNotNull(searchBox);
        assertEquals(View.GONE, searchBox.getVisibility());

        // Rotating a display whose width is within a few pixels of
        // R.dimen.settings_min_multi_column_screen_width settles into two-column mode. The
        // one-shot listener that refreshes |mUseMultiColumn| can read the pre-layout
        // single-column value and never run again, leaving the cache stale. isLayoutOpen() reports
        // the live two-column state, so pairing the two used to report main settings as hidden and
        // hide the search box, with no way back: the pane is not slideable in two-column mode, so
        // onPanelClosed() never fires. https://crbug.com/562493964
        mUseMultiColumn = true;

        mCoordinator.onSlideStateUpdated(MultiColumnSettings.SlideState.OPENED);

        // The search box recovers instead of staying hidden.
        assertEquals(View.VISIBLE, searchBox.getVisibility());
    }

    @Test
    public void testExitSearchState_whenShownInTab_multiColumn_focusesSearchBox() {
        setUpMultiColumnSettings();
        mUseMultiColumn = true;
        mCoordinator = createCoordinator(/* shownInTab= */ true);
        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        View searchBox = mActivity.findViewById(R.id.search_box);
        assertNotNull(searchBox);

        mCoordinator.setFragmentState(SettingsSearchCoordinator.FS_SEARCH);
        searchBox.setVisibility(View.GONE);

        mCoordinator.exitSearchState();
        assertEquals(View.VISIBLE, searchBox.getVisibility());
        assertTrue(searchBox.isFocused());
    }

    @Test
    public void testExitSearchState_whenColumnModeCacheIsStale_showsSearchBox() {
        setUpMultiColumnSettings();
        mUseMultiColumn = true;
        mCoordinator = createCoordinator(/* shownInTab= */ true);
        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        View searchBox = mActivity.findViewById(R.id.search_box);
        assertNotNull(searchBox);

        // Simulate the layout callbacks having cached single-column mode even though the live
        // layout is two-column. In two-column mode the sliding pane is not slideable, so nothing
        // else would ever restore the search box. https://crbug.com/562493964
        mCoordinator.setUseMultiColumnForTesting(false);
        mCoordinator.setFragmentState(SettingsSearchCoordinator.FS_SEARCH);
        searchBox.setVisibility(View.GONE);

        mCoordinator.exitSearchState();
        ShadowLooper.idleMainLooper();

        // Search box is visible.
        assertEquals(View.VISIBLE, searchBox.getVisibility());
    }

    @Test
    public void testExitSearchIfOpen_whenSearchIsOpen_leavesSearch() {
        setUpMultiColumnSettings();
        mUseMultiColumn = true;
        mCoordinator = createCoordinator(/* shownInTab= */ true);
        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        View searchBox = mActivity.findViewById(R.id.search_box);
        assertNotNull(searchBox);
        mCoordinator.setFragmentState(SettingsSearchCoordinator.FS_SEARCH);
        searchBox.setVisibility(View.GONE);

        mCoordinator.exitSearchIfOpen();

        assertFalse(mCoordinator.isSearchOpen());
        assertEquals(View.VISIBLE, searchBox.getVisibility());
    }

    @Test
    public void testExitSearchIfOpen_whenBrowsingResults_leavesSearch() {
        SettingsIndexDataHolder.getForProfile(mProfile).resetNeedsIndexing();

        setUpMultiColumnSettings();
        mUseMultiColumn = true;
        FragmentManager fragmentManager = mActivity.getSupportFragmentManager();
        TestDetailFragment initialDetailFragment = new TestDetailFragment();
        fragmentManager
                .beginTransaction()
                .add(R.id.preferences_detail, initialDetailFragment)
                .commitNow();

        mCoordinator = createCoordinator(/* shownInTab= */ true);
        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        // Enter search, display results, and open a result page (FS_RESULTS) plus a subpage on
        // top of it.
        View searchBox = mActivity.findViewById(R.id.search_box);
        assertNotNull(searchBox);
        searchBox.performClick();
        fragmentManager.executePendingTransactions();
        ShadowLooper.idleMainLooper();

        var entry =
                new SettingsIndexData.Entry.Builder(
                                "theme_id", "theme_key", "Theme", "MainSettings")
                        .build();
        var results = new SettingsIndexData.SearchResults();
        results.addItem(entry, 100);
        mCoordinator.displayResultsFragment(results);
        fragmentManager.executePendingTransactions();

        fragmentManager
                .beginTransaction()
                .replace(R.id.preferences_detail, new Fragment())
                .addToBackStack(SettingsSearchCoordinator.RESULT_BACKSTACK)
                .setReorderingAllowed(true)
                .commit();
        fragmentManager
                .beginTransaction()
                .replace(R.id.preferences_detail, new Fragment())
                .addToBackStack(null)
                .setReorderingAllowed(true)
                .commit();
        fragmentManager.executePendingTransactions();
        mCoordinator.setFragmentState(SettingsSearchCoordinator.FS_RESULTS);
        assertTrue(mCoordinator.isSearchOpen());

        mCoordinator.exitSearchIfOpen();
        fragmentManager.executePendingTransactions();
        ShadowLooper.idleMainLooper();

        // Search stands down and puts its own UI back, the same as it does from FS_SEARCH.
        //
        // Unwinding the pages opened from the results is deliberately not asserted here: it
        // belongs to the caller that is taking the screen away. The only caller,
        // SettingsPageFragmentDelegateImpl#updateForUrl, goes on to show the new page with
        // addToBackStack = false, and MultiColumnSettings#showDetailFragment pops the whole back
        // stack from entry 0 inclusive before replacing the container.
        assertFalse(mCoordinator.isSearchOpen());
        assertEquals(View.VISIBLE, searchBox.getVisibility());
        View queryContainer = mActivity.findViewById(R.id.search_query_container);
        assertEquals(View.GONE, queryContainer.getVisibility());
    }

    @Test
    public void testExitSearchIfOpen_whenSearchIsNotOpen_doesNothing() {
        setUpMultiColumnSettings();
        mUseMultiColumn = true;
        mCoordinator = createCoordinator(/* shownInTab= */ true);
        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        // Browsing settings normally. Exiting a search that is not open would pop a back stack
        // belonging to whatever is on screen.
        assertFalse(mCoordinator.isSearchOpen());
        View queryContainer = mActivity.findViewById(R.id.search_query_container);
        assertNotNull(queryContainer);
        queryContainer.setVisibility(View.VISIBLE);

        mCoordinator.exitSearchIfOpen();

        assertEquals(View.VISIBLE, queryContainer.getVisibility());
    }

    /** Regression test for https://crbug.com/572594190. */
    @Test
    public void testStaleIndexWhileBrowsingResults_rebuildsAndRefreshesResultsOnReturn() {
        SettingsIndexData indexData = SettingsIndexDataHolder.getForProfile(mProfile);
        indexData.resetNeedsIndexing();
        var entry =
                new SettingsIndexData.Entry.Builder(
                                PreferenceParser.createUniqueId("ManageSyncSettings", "sign_out"),
                                "sign_out",
                                "Sign out",
                                "ManageSyncSettings")
                        .build();
        indexData.addEntry(entry.id, entry);

        setUpMultiColumnSettings();
        mUseMultiColumn = true;
        FragmentManager fragmentManager = mActivity.getSupportFragmentManager();
        mCoordinator = createCoordinator(/* shownInTab= */ true);
        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        // Enter search, show a result for "Sign out" and open it.
        View searchBox = mActivity.findViewById(R.id.search_box);
        searchBox.performClick();
        fragmentManager.executePendingTransactions();
        ShadowLooper.idleMainLooper();
        EditText queryEdit = mActivity.findViewById(R.id.search_query);
        queryEdit.setText("sign out");
        var results = new SettingsIndexData.SearchResults();
        results.addItem(entry, 100);
        mCoordinator.displayResultsFragment(results);
        fragmentManager.executePendingTransactions();
        fragmentManager
                .beginTransaction()
                .replace(R.id.preferences_detail, new Fragment())
                .addToBackStack(SettingsSearchCoordinator.RESULT_BACKSTACK)
                .setReorderingAllowed(true)
                .commit();
        fragmentManager.executePendingTransactions();
        mCoordinator.setFragmentState(SettingsSearchCoordinator.FS_RESULTS);

        // Signing out on the account page marks the index stale and asks for the results to be
        // refreshed on return. See ManageSyncSettings#onPrimaryAccountChanged().
        indexData.setNeedsIndexing();
        indexData.setRefreshResult(true);

        // The result page closing returns to the results, rebuilds the index and re-runs the
        // query. Building the real index needs native, so pretend the rebuild happened.
        indexData.resetNeedsIndexing();
        mCoordinator.handleBackAction();
        fragmentManager.executePendingTransactions();
        assertFalse(indexData.shouldRefreshResult());
        assertTrue(mCoordinator.isSearchOpen());
        View queryContainer = mActivity.findViewById(R.id.search_query_container);
        assertEquals(View.VISIBLE, queryContainer.getVisibility());
        mCoordinator.destroy();
    }

    /** Regression test for https://crbug.com/572594190. */
    @Test
    public void testRecentSearches_omitEntriesNoLongerInIndex() {
        SettingsIndexData indexData = SettingsIndexDataHolder.getForProfile(mProfile);
        indexData.resetNeedsIndexing();
        var themeEntry =
                new SettingsIndexData.Entry.Builder(
                                PreferenceParser.createUniqueId("MainSettings", "theme"),
                                "theme",
                                "Theme",
                                "MainSettings")
                        .build();
        var signOutEntry =
                new SettingsIndexData.Entry.Builder(
                                PreferenceParser.createUniqueId("ManageSyncSettings", "sign_out"),
                                "sign_out",
                                "Sign out",
                                "ManageSyncSettings")
                        .build();
        indexData.addEntry(themeEntry.id, themeEntry);
        RecentSearchQueue.getInstance(mProfile).add(themeEntry);
        RecentSearchQueue.getInstance(mProfile).add(signOutEntry);

        setUpMultiColumnSettings();
        mUseMultiColumn = true;
        mCoordinator = createCoordinator(/* shownInTab= */ true);
        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();
        mCoordinator.enterSearchState(/* isRestored= */ false);

        // "Sign out" was searched for, but is no longer a setting that exists (e.g. after
        // signing out), so it is not offered as a recent search.
        var recents = mCoordinator.getRecentSearchesInIndex();
        assertEquals(1, recents.size());
        assertEquals(themeEntry.id, recents.get(0).id);
        mCoordinator.destroy();
    }

    /**
     * Subclass of Fragment to represent the initial detail pane fragment (e.g. Google services).
     */
    public static class TestDetailFragment extends Fragment {
        public TestDetailFragment() {}
    }

    @Test
    public void testSearchInMultiColumnThenExitSearchRestoresDetailFragment() {
        // Initialize an empty SettingsIndexData and mark it as indexed to prevent
        // enterSearchState() from attempting to build the real search index across all
        // registered settings fragments in SearchIndexProviderRegistry (which requires
        // native/feature flag configuration in unit tests).
        SettingsIndexDataHolder.getForProfile(mProfile).resetNeedsIndexing();

        setUpMultiColumnSettings();
        mUseMultiColumn = true;

        // Add initial detail fragment representing Google services in the detail pane.
        FragmentManager fragmentManager = mActivity.getSupportFragmentManager();
        TestDetailFragment initialDetailFragment = new TestDetailFragment();
        fragmentManager
                .beginTransaction()
                .add(R.id.preferences_detail, initialDetailFragment)
                .commitNow();

        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        // Verify initial UI state in multi-column mode.
        View searchBox = mActivity.findViewById(R.id.search_box);
        View queryContainer = mActivity.findViewById(R.id.search_query_container);
        assertNotNull(searchBox);
        assertNotNull(queryContainer);
        assertEquals(View.VISIBLE, searchBox.getVisibility());
        assertEquals(View.GONE, queryContainer.getVisibility());
        assertNotNull(SettingsIndexDataHolder.getForProfile(mProfile));
        assertFalse(SettingsIndexDataHolder.getForProfile(mProfile).needsIndexing());

        // 1. Click search box to enter search state in multi-column mode.
        searchBox.performClick();
        fragmentManager.executePendingTransactions();
        ShadowLooper.idleMainLooper();

        assertEquals(View.GONE, searchBox.getVisibility());
        assertEquals(View.VISIBLE, queryContainer.getVisibility());

        // 2. Enter search query and simulate search results appearing.
        EditText queryEdit = mActivity.findViewById(R.id.search_query);
        assertNotNull(queryEdit);
        queryEdit.setText("Theme");

        var entry =
                new SettingsIndexData.Entry.Builder(
                                "theme_id", "theme_key", "Theme", "MainSettings")
                        .build();
        var results = new SettingsIndexData.SearchResults();
        results.addItem(entry, 100);
        mCoordinator.displayResultsFragment(results);
        fragmentManager.executePendingTransactions();
        ShadowLooper.idleMainLooper();

        // Verify search results fragment is displayed in the detail container.
        Fragment resultFragment =
                fragmentManager.findFragmentByTag(SettingsSearchCoordinator.RESULT_FRAGMENT);
        assertNotNull(resultFragment);
        assertTrue(resultFragment instanceof SearchResultsPreferenceFragment);
        assertEquals(resultFragment, fragmentManager.findFragmentById(R.id.preferences_detail));

        // 3. Click back arrow icon to exit search.
        View backArrow = mActivity.findViewById(R.id.back_arrow_icon);
        assertNotNull(backArrow);
        backArrow.performClick();
        fragmentManager.executePendingTransactions();
        ShadowLooper.idleMainLooper();

        // 4. Verify search box is restored and search query container is hidden.
        assertEquals(View.VISIBLE, searchBox.getVisibility());
        assertEquals(View.GONE, queryContainer.getVisibility());

        // 5. Verify search results fragment is removed.
        assertNull(fragmentManager.findFragmentByTag(SettingsSearchCoordinator.RESULT_FRAGMENT));

        // 6. Verify initial detail fragment is restored in the detail pane.
        Fragment currentDetail = fragmentManager.findFragmentById(R.id.preferences_detail);
        assertNotNull(currentDetail);
        assertEquals(initialDetailFragment, currentDetail);
    }

    @Test
    public void testInitializeMultiColumnSearchUi_whenFragmentViewNull_doesNotCrash() {
        when(mMultiColumnSettings.getView()).thenReturn(null);
        when(mMultiColumnSettings.getSlidingPaneLayoutOrNull()).thenReturn(null);

        // Call initializeSearchUi which posts initializeMultiColumnSearchUi to the handler.
        mCoordinator.initializeSearchUi(null);

        // Execute posted runnables on main looper. Should not throw IllegalStateException.
        ShadowLooper.idleMainLooper();

        View searchBox = mActivity.findViewById(R.id.search_box);
        assertNotNull(searchBox);
        assertEquals(View.GONE, searchBox.getVisibility());
    }

    @Test
    public void testInitializeMultiColumnSearchUi_whenCoordinatorDestroyed_doesNotCrash() {
        when(mMultiColumnSettings.getView()).thenReturn(null);
        when(mMultiColumnSettings.getSlidingPaneLayoutOrNull()).thenReturn(null);

        mCoordinator.initializeSearchUi(null);
        mCoordinator.destroy();

        // Flush any remaining tasks; should be a no-op or handled gracefully without crashing.
        ShadowLooper.idleMainLooper();
    }

    @Test
    public void testClickSearchIcon_entersSearchState() {
        SettingsIndexDataHolder.getForProfile(mProfile).resetNeedsIndexing();
        setUpMultiColumnSettings();
        mUseMultiColumn = true;

        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        View searchBox = mActivity.findViewById(R.id.search_box);
        View searchIcon = searchBox.requireViewById(R.id.search_icon);
        View queryContainer = mActivity.findViewById(R.id.search_query_container);
        EditText queryEdit = mActivity.findViewById(R.id.search_query);

        assertEquals(View.VISIBLE, searchBox.getVisibility());
        assertEquals(View.GONE, queryContainer.getVisibility());

        searchIcon.performClick();
        ShadowLooper.idleMainLooper();

        assertEquals(View.GONE, searchBox.getVisibility());
        assertEquals(View.VISIBLE, queryContainer.getVisibility());
        assertTrue(queryEdit.isFocused());
    }

    @Test
    public void testTouchSearchBox_whenUnfocused_entersSearchState() {
        SettingsIndexDataHolder.getForProfile(mProfile).resetNeedsIndexing();
        setUpMultiColumnSettings();
        mUseMultiColumn = true;
        mCoordinator = createCoordinator(/* shownInTab= */ true);
        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        View searchBox = mActivity.findViewById(R.id.search_box);
        View queryContainer = mActivity.findViewById(R.id.search_query_container);
        EditText queryEdit = mActivity.findViewById(R.id.search_query);

        // Focus another view so searchBox is unfocused.
        View otherView = new View(mActivity);
        otherView.setFocusable(true);
        otherView.setFocusableInTouchMode(true);
        ((ViewGroup) mActivity.findViewById(R.id.settings_activity)).addView(otherView);
        otherView.requestFocus();
        assertFalse(searchBox.isFocused());

        MotionEvent downEvent = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 10f, 10f, 0);
        MotionEvent upEvent = MotionEvent.obtain(0, 0, MotionEvent.ACTION_UP, 10f, 10f, 0);
        searchBox.dispatchTouchEvent(downEvent);
        searchBox.dispatchTouchEvent(upEvent);
        downEvent.recycle();
        upEvent.recycle();

        ShadowLooper.idleMainLooper();

        assertEquals(View.GONE, searchBox.getVisibility());
        assertEquals(View.VISIBLE, queryContainer.getVisibility());
        assertTrue(queryEdit.isFocused());
    }

    @Test
    public void testTouchSearchBox_whenUnfocused_dragDoesNotEnterSearchState() {
        SettingsIndexDataHolder.getForProfile(mProfile).resetNeedsIndexing();
        setUpMultiColumnSettings();
        mUseMultiColumn = true;
        mCoordinator = createCoordinator(/* shownInTab= */ true);
        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        View searchBox = mActivity.findViewById(R.id.search_box);
        View queryContainer = mActivity.findViewById(R.id.search_query_container);

        // Focus another view so searchBox is unfocused.
        View otherView = new View(mActivity);
        otherView.setFocusable(true);
        otherView.setFocusableInTouchMode(true);
        ((ViewGroup) mActivity.findViewById(R.id.settings_activity)).addView(otherView);
        otherView.requestFocus();
        assertFalse(searchBox.isFocused());

        // Dispatch a drag motion exceeding touch slop.
        MotionEvent downEvent = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 10f, 10f, 0);
        MotionEvent upEvent = MotionEvent.obtain(0, 0, MotionEvent.ACTION_UP, 10f, 100f, 0);
        searchBox.dispatchTouchEvent(downEvent);
        searchBox.dispatchTouchEvent(upEvent);
        downEvent.recycle();
        upEvent.recycle();

        ShadowLooper.idleMainLooper();

        assertEquals(View.VISIBLE, searchBox.getVisibility());
        assertEquals(View.GONE, queryContainer.getVisibility());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void testSearchLensButton_whenCollapsibleSearchBoxDisabled_isNotInflated() {
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);

        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        assertNull(mActivity.findViewById(R.id.search_lens_button));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void testClickSearchLensButton_onlyEntersSearchStateWhenIntendedVisible() {
        SettingsIndexDataHolder.getForProfile(mProfile).resetNeedsIndexing();
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);

        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        View searchBox = mActivity.findViewById(R.id.search_box);
        View lensButton = mActivity.findViewById(R.id.search_lens_button);
        View queryContainer = mActivity.findViewById(R.id.search_query_container);
        assertNotNull(lensButton);
        assertEquals(View.GONE, lensButton.getVisibility());
        assertFalse(mCoordinator.isSearchLensButtonVisibleForTesting());
        assertEquals(
                Gravity.END | Gravity.CENTER_VERTICAL,
                ((Toolbar.LayoutParams) lensButton.getLayoutParams()).gravity);
        assertEquals(
                mActivity.getString(R.string.search_in_settings_hint), lensButton.getTooltipText());

        // Clicking while intended-hidden is ignored even if performClick() is invoked directly.
        lensButton.performClick();
        ShadowLooper.idleMainLooper();
        assertFalse(mCoordinator.isSearchOpen());
        assertEquals(View.GONE, searchBox.getVisibility());
        assertEquals(View.GONE, queryContainer.getVisibility());

        // Showing makes intended visibility true.
        mCoordinator.setSearchLensButtonVisible(/* visible= */ true);
        assertTrue(mCoordinator.isSearchLensButtonVisibleForTesting());
        assertEquals(View.VISIBLE, lensButton.getVisibility());

        mCoordinator.setSearchLensButtonVisible(/* visible= */ false);
        assertFalse(mCoordinator.isSearchLensButtonVisibleForTesting());
        assertEquals(View.GONE, lensButton.getVisibility());

        mCoordinator.setSearchLensButtonVisible(/* visible= */ true);
        assertTrue(mCoordinator.isSearchLensButtonVisibleForTesting());
        assertEquals(View.VISIBLE, lensButton.getVisibility());

        lensButton.performClick();
        ShadowLooper.idleMainLooper();

        assertEquals(View.GONE, searchBox.getVisibility());
        assertEquals(View.VISIBLE, queryContainer.getVisibility());
        assertTrue(mCoordinator.isSearchOpen());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void testSetSearchLensButtonVisible_updatesVisibilityAndNoOpsWhenUnchanged() {
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);

        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        View lensButton = mActivity.findViewById(R.id.search_lens_button);
        assertEquals(View.GONE, lensButton.getVisibility());
        assertFalse(mCoordinator.isSearchLensButtonVisibleForTesting());
        assertNull(mCoordinator.getSearchLensButtonFadeTransitionForTesting());

        // Calling with the current visibility state is a no-op and does not inflate the transition.
        mCoordinator.setSearchLensButtonVisible(/* visible= */ false);
        assertEquals(View.GONE, lensButton.getVisibility());
        assertFalse(mCoordinator.isSearchLensButtonVisibleForTesting());
        assertNull(mCoordinator.getSearchLensButtonFadeTransitionForTesting());

        // Show updates visibility and inflates the transition.
        mCoordinator.setSearchLensButtonVisible(/* visible= */ true);
        assertNotNull(mCoordinator.getSearchLensButtonFadeTransitionForTesting());
        assertTrue(mCoordinator.isSearchLensButtonVisibleForTesting());
        assertEquals(View.VISIBLE, lensButton.getVisibility());

        // Calling with the current visibility state (true) is a no-op.
        mCoordinator.setSearchLensButtonVisible(/* visible= */ true);
        assertTrue(mCoordinator.isSearchLensButtonVisibleForTesting());
        assertEquals(View.VISIBLE, lensButton.getVisibility());

        // Hide updates visibility back to GONE.
        mCoordinator.setSearchLensButtonVisible(/* visible= */ false);
        assertFalse(mCoordinator.isSearchLensButtonVisibleForTesting());
        assertEquals(View.GONE, lensButton.getVisibility());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void testSetSearchLensButtonVisible_reverseDuringFadeOut_endsVisible() {
        SettingsIndexDataHolder.getForProfile(mProfile).resetNeedsIndexing();
        // Attach the activity window so laid-out views have a valid WindowId (required by
        // android.transition.Transition#pause and #forceToEnd when matching running animators).
        View decor = mActivity.getWindow().getDecorView();
        mActivity.getWindowManager().addView(decor, mActivity.getWindow().getAttributes());
        try {
            setUpMultiColumnSettings();
            mUseMultiColumn = false;
            when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);

            mCoordinator.initializeSearchUi(null);
            ShadowLooper.idleMainLooper();

            View rootView = mActivity.findViewById(R.id.settings_activity);
            int widthSpec = View.MeasureSpec.makeMeasureSpec(1000, View.MeasureSpec.EXACTLY);
            int heightSpec = View.MeasureSpec.makeMeasureSpec(600, View.MeasureSpec.EXACTLY);
            rootView.measure(widthSpec, heightSpec);
            rootView.layout(0, 0, 1000, 600);
            assertNotNull(mToolbar.getWindowId());

            View lensButton = mActivity.findViewById(R.id.search_lens_button);
            mCoordinator.setSearchLensButtonVisible(/* visible= */ true);
            mToolbar.getViewTreeObserver().dispatchOnPreDraw();
            ShadowLooper.idleMainLooper(1, TimeUnit.SECONDS);
            rootView.measure(widthSpec, heightSpec);
            rootView.layout(0, 0, 1000, 600);
            assertEquals(View.VISIBLE, lensButton.getVisibility());
            assertTrue(mCoordinator.isSearchLensButtonVisibleForTesting());

            // 1. Start an animated fade-out and dispatch pre-draw so Visibility.onDisappear begins
            // the fade-out animation (keeping transition-visibility VISIBLE until the fade ends).
            mCoordinator.setSearchLensButtonVisible(/* visible= */ false);
            mToolbar.getViewTreeObserver().dispatchOnPreDraw();
            assertFalse(mCoordinator.isSearchLensButtonVisibleForTesting());
            assertEquals(View.VISIBLE, lensButton.getVisibility());

            // Clicking during the fade-out window must not enter search because the intended state
            // is hidden.
            lensButton.performClick();
            assertFalse(mCoordinator.isSearchOpen());

            // Reverse with an animated show mid-fade-out -> must end VISIBLE after the fade
            // duration elapses.
            mCoordinator.setSearchLensButtonVisible(/* visible= */ true);
            mToolbar.getViewTreeObserver().dispatchOnPreDraw();
            ShadowLooper.idleMainLooper(1, TimeUnit.SECONDS);
            assertTrue(mCoordinator.isSearchLensButtonVisibleForTesting());
            assertEquals(View.VISIBLE, lensButton.getVisibility());

            // 2. Start another animated fade-out, enable reduced motion, and reverse with
            // setSearchLensButtonVisible(true) -> endTransitions(mActionBar) forces the fade-out
            // to end immediately so the button is set to VISIBLE without animation.
            mCoordinator.setSearchLensButtonVisible(/* visible= */ false);
            mToolbar.getViewTreeObserver().dispatchOnPreDraw();
            assertFalse(mCoordinator.isSearchLensButtonVisibleForTesting());
            assertEquals(View.VISIBLE, lensButton.getVisibility());

            var resolver = ContextUtils.getApplicationContext().getContentResolver();
            Settings.Global.putFloat(resolver, Settings.Global.ANIMATOR_DURATION_SCALE, 0f);
            AccessibilityState.setDelegateForTesting(null);
            assertTrue(AccessibilityState.prefersReducedMotion());

            mCoordinator.setSearchLensButtonVisible(/* visible= */ true);
            ShadowLooper.idleMainLooper(1, TimeUnit.SECONDS);
            assertTrue(mCoordinator.isSearchLensButtonVisibleForTesting());
            assertEquals(View.VISIBLE, lensButton.getVisibility());
        } finally {
            TransitionManager.endTransitions(mToolbar);
            mActivity.getWindowManager().removeViewImmediate(decor);
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void testSetSearchLensButtonVisible_prefersReducedMotion_skipsTransition() {
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);

        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        View lensButton = mActivity.findViewById(R.id.search_lens_button);
        var resolver = ContextUtils.getApplicationContext().getContentResolver();
        Settings.Global.putFloat(resolver, Settings.Global.ANIMATOR_DURATION_SCALE, 0f);
        AccessibilityState.setDelegateForTesting(null);
        assertTrue(AccessibilityState.prefersReducedMotion());

        mCoordinator.setSearchLensButtonVisible(/* visible= */ true);
        assertEquals(View.VISIBLE, lensButton.getVisibility());
        assertTrue(mCoordinator.isSearchLensButtonVisibleForTesting());
        assertNull(mCoordinator.getSearchLensButtonFadeTransitionForTesting());

        mCoordinator.setSearchLensButtonVisible(/* visible= */ false);
        assertEquals(View.GONE, lensButton.getVisibility());
        assertFalse(mCoordinator.isSearchLensButtonVisibleForTesting());
        assertNull(mCoordinator.getSearchLensButtonFadeTransitionForTesting());

        // Once reduced motion is turned off, setSearchLensButtonVisible inflates the fade
        // transition.
        Settings.Global.putFloat(resolver, Settings.Global.ANIMATOR_DURATION_SCALE, 1f);
        AccessibilityState.setDelegateForTesting(null);
        assertFalse(AccessibilityState.prefersReducedMotion());

        mCoordinator.setSearchLensButtonVisible(/* visible= */ true);
        assertNotNull(mCoordinator.getSearchLensButtonFadeTransitionForTesting());
        assertEquals(View.VISIBLE, lensButton.getVisibility());
        mCoordinator.setSearchLensButtonVisible(/* visible= */ false);
        assertEquals(View.GONE, lensButton.getVisibility());
    }

    /**
     * Regression test for crbug.com/572594190: exitSearchState() called from onTitleUpdated()
     * during FragmentLifecycleCallbacks.onFragmentResumed() must not throw
     * IllegalStateException("FragmentManager is already executing transactions").
     */
    @Test
    public void testOnTitleUpdated_duringFragmentTransaction_doesNotCrash() {
        SettingsIndexDataHolder.getForProfile(mProfile).resetNeedsIndexing();
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        mActivityController.start().resume();

        FragmentManager fragmentManager = mActivity.getSupportFragmentManager();
        // Mimic MultiColumnSettings.FragmentTracker calling onTitleUpdated() from
        // onFragmentResumed() while FragmentManager is executing transactions.
        fragmentManager.registerFragmentLifecycleCallbacks(
                new FragmentManager.FragmentLifecycleCallbacks() {
                    @Override
                    public void onFragmentResumed(FragmentManager fm, Fragment f) {
                        mCoordinator.onTitleUpdated();
                    }
                },
                /* recursive= */ false);

        mCoordinator = createCoordinator(/* shownInTab= */ true);
        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        // Enter search and display results (un-backstacked RESULT_FRAGMENT replaces EMPTY_FRAGMENT
        // on back stack entry #0).
        View searchBox = mActivity.findViewById(R.id.search_box);
        searchBox.performClick();
        fragmentManager.executePendingTransactions();
        ShadowLooper.idleMainLooper();

        var entry =
                new SettingsIndexData.Entry.Builder(
                                "sign_out_id", "sign_out_key", "Sign out", "ManageSyncSettings")
                        .build();
        var results = new SettingsIndexData.SearchResults();
        results.addItem(entry, 100);
        mCoordinator.displayResultsFragment(results);
        fragmentManager.executePendingTransactions();
        ShadowLooper.idleMainLooper();

        // Pop the initial search back stack entry so backStackEntryCount becomes 0 while
        // RESULT_FRAGMENT is still attached, then push and pop a fragment so onFragmentResumed()
        // fires with backStackEntryCount == 0 while FragmentManager is executing transactions.
        fragmentManager.popBackStackImmediate();
        mCoordinator.setFragmentState(SettingsSearchCoordinator.FS_RESULTS);
        fragmentManager
                .beginTransaction()
                .replace(R.id.preferences_detail, new TestDetailFragment())
                .addToBackStack(SettingsSearchCoordinator.RESULT_BACKSTACK)
                .setReorderingAllowed(true)
                .commit();
        fragmentManager.executePendingTransactions();

        // Popping triggers SearchResultsPreferenceFragment.onFragmentResumed() ->
        // mCoordinator.onTitleUpdated() -> exitSearchState() while FragmentManager is executing
        // transactions.
        fragmentManager.popBackStackImmediate();
        ShadowLooper.idleMainLooper();

        assertFalse(mCoordinator.isSearchOpen());
        assertNull(fragmentManager.findFragmentByTag(SettingsSearchCoordinator.RESULT_FRAGMENT));
    }

    /**
     * Regression test for crbug.com/572594190: When a result fragment opened from search finishes
     * itself (e.g. ManageSyncSettings calling finishCurrentSettings() on sign-out) in single-column
     * mode on a tablet, SettingsSearchCoordinator must return to FS_SEARCH, restore the search
     * query bar, and cleanly exit search on the next back action.
     */
    @Test
    public void
            testResultFragmentFinishesItself_inSingleColumnMode_returnsToSearchAndExitsCleanly() {
        SettingsIndexDataHolder.getForProfile(mProfile).resetNeedsIndexing();
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        mActivityController.start().resume();

        FragmentManager fragmentManager = mActivity.getSupportFragmentManager();
        fragmentManager.registerFragmentLifecycleCallbacks(
                new FragmentManager.FragmentLifecycleCallbacks() {
                    @Override
                    public void onFragmentResumed(FragmentManager fm, Fragment f) {
                        mCoordinator.onTitleUpdated();
                    }
                },
                /* recursive= */ false);

        mCoordinator = createCoordinator(/* shownInTab= */ true);
        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        // 1. Enter search state and display search results in single-column mode.
        View searchBox = mActivity.findViewById(R.id.search_box);
        View queryContainer = mActivity.findViewById(R.id.search_query_container);
        searchBox.performClick();
        fragmentManager.executePendingTransactions();
        ShadowLooper.idleMainLooper();

        var entry =
                new SettingsIndexData.Entry.Builder(
                                "sign_out_id",
                                "sign_out_key",
                                "Sign out",
                                TestDetailFragment.class.getName())
                        .build();
        var results = new SettingsIndexData.SearchResults();
        results.addItem(entry, 100);
        mCoordinator.displayResultsFragment(results);
        fragmentManager.executePendingTransactions();
        ShadowLooper.idleMainLooper();

        SearchResultsPreferenceFragment resultsFragment =
                (SearchResultsPreferenceFragment)
                        fragmentManager.findFragmentByTag(
                                SettingsSearchCoordinator.RESULT_FRAGMENT);
        assertNotNull(resultsFragment);

        // 2. Open the result fragment (simulating tapping "Sign out" in search results).
        fragmentManager
                .beginTransaction()
                .replace(R.id.preferences_detail, new TestDetailFragment())
                .addToBackStack(SettingsSearchCoordinator.RESULT_BACKSTACK)
                .setReorderingAllowed(true)
                .commit();
        fragmentManager.executePendingTransactions();
        mCoordinator.setFragmentState(SettingsSearchCoordinator.FS_RESULTS);
        queryContainer.setVisibility(View.GONE);
        assertTrue(mCoordinator.shouldShowNavigationIcon());

        // 3. Simulate the result fragment finishing itself (e.g. ManageSyncSettings on sign-out
        // calling finishCurrentSettings(), which pops the back stack directly).
        fragmentManager.popBackStack();
        fragmentManager.executePendingTransactions();
        ShadowLooper.idleMainLooper();

        // Search UI should return to FS_SEARCH: query container visible and toolbar navigation
        // back arrow hidden.
        assertTrue(mCoordinator.isSearchOpen());
        assertEquals(View.VISIBLE, queryContainer.getVisibility());
        assertFalse(mCoordinator.shouldShowNavigationIcon());

        // 4. Pressing back now should exit search cleanly and remove RESULT_FRAGMENT.
        assertTrue(mCoordinator.handleBackAction());
        fragmentManager.executePendingTransactions();
        ShadowLooper.idleMainLooper();

        assertFalse(mCoordinator.isSearchOpen());
        assertEquals(View.GONE, queryContainer.getVisibility());
        assertNull(fragmentManager.findFragmentByTag(SettingsSearchCoordinator.RESULT_FRAGMENT));
    }

    /**
     * Regression test for crbug.com/574207996: When SettingsIndexData is created statically (e.g.
     * via ensureIndexBuilt() during breadcrumb computation in SettingsActivity.onCreate()) without
     * the user ever entering search mode, destroying the coordinator must still reset that
     * profile's SettingsIndexData so stale entries do not leak into subsequent Settings sessions.
     */
    @Test
    public void testDestroy_resetsIndexDataWhenBuiltStaticallyWithoutEnteringSearch() {
        SettingsIndexDataHolder.getForProfile(mProfile).resetNeedsIndexing();
        SettingsIndexData indexData =
                SettingsSearchCoordinator.ensureIndexBuilt(mActivity, mProfile);
        assertNotNull(indexData);
        assertFalse(indexData.needsIndexing());

        mCoordinator.destroy();

        SettingsIndexData newIndexData = SettingsIndexDataHolder.getForProfile(mProfile);
        assertNotSame(indexData, newIndexData);
        assertTrue(newIndexData.needsIndexing());
    }

    @Test
    public void testDestroy_doesNotResetOtherProfilesIndexData() {
        Profile otherProfile = mock(Profile.class);
        when(otherProfile.getOriginalProfile()).thenReturn(otherProfile);
        SettingsIndexData indexData = SettingsIndexDataHolder.getForProfile(mProfile);
        indexData.resetNeedsIndexing();
        SettingsIndexData otherIndexData = SettingsIndexDataHolder.getForProfile(otherProfile);
        otherIndexData.resetNeedsIndexing();

        mCoordinator.destroy();

        assertNotSame(indexData, SettingsIndexDataHolder.getForProfile(mProfile));
        assertSame(otherIndexData, SettingsIndexDataHolder.getForProfile(otherProfile));
        assertFalse(otherIndexData.needsIndexing());
    }

    /**
     * Minimal {@link MainSettings} subclass that populates 30 plain preferences and delegates to
     * {@link MainSettings#maybeAddSearchHeaderPreference()} so tests can exercise the header
     * preference, adapter positions, containment styling, and scroll listener wiring in
     * Robolectric.
     */
    public static class HeaderTestMainSettings extends MainSettings {
        boolean mPreferenceTreeClicked;

        @Override
        public void onCreatePreferences(
                @Nullable Bundle savedInstanceState, @Nullable String rootKey) {
            PreferenceScreen screen = getPreferenceManager().createPreferenceScreen(getContext());
            setPreferenceScreen(screen);
            for (int i = 0; i < 30; i++) {
                Preference pref = new Preference(getContext());
                pref.setKey("test_pref_" + i);
                pref.setTitle("Test Preference " + i);
                screen.addPreference(pref);
            }
            maybeAddSearchHeaderPreference();
        }

        @Override
        public boolean onPreferenceTreeClick(Preference preference) {
            mPreferenceTreeClicked = true;
            return super.onPreferenceTreeClick(preference);
        }
    }

    private void setUpMainSettingsDependencies() {
        IdentityServicesProvider.setInstanceForTests(mIdentityServicesProvider);
        when(mIdentityServicesProvider.getSigninManager(any())).thenReturn(mSigninManager);
        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);
        SyncServiceFactory.setInstanceForTesting(mSyncService);
    }

    private HeaderTestMainSettings attachHeaderTestMainSettings(
            FragmentManager fm, int containerId, Profile profile) {
        setUpMainSettingsDependencies();
        ViewGroup rootView = mActivity.findViewById(R.id.settings_activity);
        if (rootView.findViewById(containerId) == null) {
            FrameLayout container = new FrameLayout(mActivity);
            container.setId(containerId);
            rootView.addView(container);
        }
        if (!mActivityStarted) {
            mActivityStarted = true;
            mActivityController.start().resume().visible();
        }
        HeaderTestMainSettings mainSettings = new HeaderTestMainSettings();
        mainSettings.setProfile(profile);
        mainSettings.setSkipUpdatePreferencesForTesting(true);
        fm.beginTransaction().replace(containerId, mainSettings).commitNow();
        layoutRootView();
        return mainSettings;
    }

    private MainSettings attachRealMainSettings() {
        setUpMainSettingsDependencies();
        when(mIdentityServicesProvider.getIdentityManager(any())).thenReturn(mIdentityManager);
        AccountManagerFacadeProvider.setInstanceForTests(mAccountManagerFacade);
        when(mAccountManagerFacade.getAccounts()).thenReturn(new Promise<>());
        TrackerFactory.setTrackerForTests(mTracker);
        DefaultBrowserPromoUtils.setInstanceForTesting(mDefaultBrowserPromoUtils);
        GlicEnabling.setEnabledForTesting(false);
        if (!mActivityStarted) {
            mActivityStarted = true;
            mActivityController.start().resume().visible();
        }
        MainSettings mainSettings = new MainSettings();
        mainSettings.setProfile(mProfile);
        mainSettings.setDependencies(
                ObservableSuppliers.createMonotonic(),
                ObservableSuppliers.createMonotonic(),
                mActivityResultTracker,
                ObservableSuppliers.createMonotonic(),
                ObservableSuppliers.createMonotonic());
        mainSettings.setSkipUpdatePreferencesForTesting(true);
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .replace(R.id.preferences_header, mainSettings)
                .commitNow();
        layoutRootView();
        return mainSettings;
    }

    private void layoutRootView() {
        View rootView = mActivity.findViewById(R.id.settings_activity);
        int widthSpec = View.MeasureSpec.makeMeasureSpec(1000, View.MeasureSpec.EXACTLY);
        int heightSpec = View.MeasureSpec.makeMeasureSpec(600, View.MeasureSpec.EXACTLY);
        rootView.measure(widthSpec, heightSpec);
        rootView.layout(0, 0, 1000, 600);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    @DisableFeatures({
        ChromeFeatureList.AUTOFILL_AI_WITH_DATA_SCHEMA,
        ChromeFeatureList.SETTINGS_IA_REORGANIZATION,
        ChromeFeatureList.TTC,
        SigninFeatures.ENABLE_ACTIVITYLESS_SIGNIN_ALL_ENTRY_POINT,
        SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
        SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS,
        SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2
    })
    public void
            testRealMainSettingsCreatePreferences_whenFlagOn_addsHiddenHeaderUntilListenerSet() {
        MainSettings mainSettings = attachRealMainSettings();

        PreferenceScreen screen = mainSettings.getPreferenceScreen();
        Preference header = mainSettings.findPreference(MainSettings.PREF_SEARCH_HEADER);
        assertTrue(header instanceof ChromeBasePreference);
        assertEquals(header, screen.getPreference(0));
        assertEquals(-1, header.getOrder());
        assertFalse(header.isPersistent());
        // With no coordinator wired up, the header preference stays hidden and inert.
        assertFalse(header.isVisible());
        assertNull(header.getOnPreferenceClickListener());

        RecyclerView list = mainSettings.getListView();
        PreferencePositionCallback adapter = (PreferencePositionCallback) list.getAdapter();
        assertEquals(-1, adapter.getPreferenceAdapterPosition(MainSettings.PREF_SEARCH_HEADER));

        int[] updateCount = new int[1];
        PreferenceUpdateObserver observer = fragment -> updateCount[0]++;
        mainSettings.setPreferenceUpdateObserver(observer);

        // Same-visibility (hidden -> hidden) does not trigger notifyPreferencesUpdated().
        mainSettings.setSearchHeaderClickListener(null);
        assertFalse(header.isVisible());
        assertEquals(0, updateCount[0]);

        Preference.OnPreferenceClickListener listener1 = p -> true;
        Preference.OnPreferenceClickListener listener2 = p -> false;
        mainSettings.setSearchHeaderClickListener(listener1);
        ShadowLooper.idleMainLooper();
        layoutRootView();
        assertTrue(header.isVisible());
        assertEquals(listener1, header.getOnPreferenceClickListener());
        assertEquals(1, updateCount[0]);
        assertEquals(0, adapter.getPreferenceAdapterPosition(MainSettings.PREF_SEARCH_HEADER));

        // Same-visibility (visible -> visible) updates the listener without calling
        // notifyPreferencesUpdated().
        mainSettings.setSearchHeaderClickListener(listener2);
        assertTrue(header.isVisible());
        assertEquals(listener2, header.getOnPreferenceClickListener());
        assertEquals(1, updateCount[0]);

        mainSettings.setSearchHeaderClickListener(null);
        ShadowLooper.idleMainLooper();
        layoutRootView();
        assertFalse(header.isVisible());
        assertNull(header.getOnPreferenceClickListener());
        assertEquals(2, updateCount[0]);
        assertEquals(-1, adapter.getPreferenceAdapterPosition(MainSettings.PREF_SEARCH_HEADER));
    }

    @Test
    @DisableFeatures({
        ChromeFeatureList.AUTOFILL_AI_WITH_DATA_SCHEMA,
        ChromeFeatureList.SETTINGS_IA_REORGANIZATION,
        ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX,
        ChromeFeatureList.TTC,
        SigninFeatures.ENABLE_ACTIVITYLESS_SIGNIN_ALL_ENTRY_POINT,
        SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
        SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS,
        SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2
    })
    public void testRealMainSettingsCreatePreferences_whenFlagOff_doesNotAddSearchHeader() {
        MainSettings mainSettings = attachRealMainSettings();

        assertNull(mainSettings.findPreference(MainSettings.PREF_SEARCH_HEADER));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void testSingleColumnFlagOn_showsHeaderHidesAppBarSearchBoxAndClickEntersSearch() {
        SettingsIndexDataHolder.getForProfile(mProfile).resetNeedsIndexing();
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);
        SlidingPaneLayout.PanelSlideListener[] capturedListener =
                new SlidingPaneLayout.PanelSlideListener[1];
        SlidingPaneLayout slidingPane =
                new SlidingPaneLayout(mActivity) {
                    @Override
                    public void addPanelSlideListener(PanelSlideListener listener) {
                        capturedListener[0] = listener;
                        super.addPanelSlideListener(listener);
                    }
                };
        when(mMultiColumnSettings.getSlidingPaneLayoutOrNull()).thenReturn(slidingPane);
        HeaderTestMainSettings mainSettings =
                attachHeaderTestMainSettings(
                        mActivity.getSupportFragmentManager(), R.id.preferences_header, mProfile);
        MainSettings.Observer selectionObserver = mock(MainSettings.Observer.class);
        mainSettings.addObserver(selectionObserver);

        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();
        layoutRootView();

        View searchBox = mActivity.findViewById(R.id.search_box);
        View queryContainer = mActivity.findViewById(R.id.search_query_container);
        View detailPane = mActivity.findViewById(R.id.preferences_detail);
        RecyclerView list = mainSettings.getListView();
        Preference headerPref = mainSettings.findPreference(MainSettings.PREF_SEARCH_HEADER);

        assertTrue(headerPref.isVisible());
        assertNotNull(headerPref.getOnPreferenceClickListener());
        assertEquals(View.GONE, searchBox.getVisibility());

        ContainmentItemController controller = new ContainmentItemController(mActivity);
        var styles =
                controller.generatePreferenceStyles(
                        SettingsUtils.getVisiblePreferences(mainSettings.getPreferenceScreen()));
        assertEquals(ContainerStyle.EMPTY, styles.get(0));
        assertTrue(styles.get(1).getTopRadius() > styles.get(1).getBottomRadius());

        // Tap the header row at the top of the list -> enters search without triggering
        // onPreferenceTreeClick or MainSettings.Observer#onPreferenceSelected.
        View headerRow = list.getLayoutManager().findViewByPosition(0);
        assertEquals(list.getPaddingTop(), headerRow.getTop());
        headerRow.performClick();
        ShadowLooper.idleMainLooper();
        assertTrue(mCoordinator.isSearchOpen());
        assertFalse(mainSettings.mPreferenceTreeClicked);
        verify(selectionObserver, never()).onPreferenceSelected(any());
        assertEquals(View.VISIBLE, queryContainer.getVisibility());
        assertEquals(View.GONE, searchBox.getVisibility());

        capturedListener[0].onPanelClosed(detailPane);
        ShadowLooper.idleMainLooper();
        assertFalse(mCoordinator.isSearchOpen());
        assertEquals(View.GONE, searchBox.getVisibility());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void testSwitchToMultiColumnAndBack_togglesHeaderAndListenerAndAppBarSearchBox() {
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);
        HeaderTestMainSettings mainSettings =
                attachHeaderTestMainSettings(
                        mActivity.getSupportFragmentManager(), R.id.preferences_header, mProfile);

        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();
        layoutRootView();

        View searchBox = mActivity.findViewById(R.id.search_box);
        Preference headerPref = mainSettings.findPreference(MainSettings.PREF_SEARCH_HEADER);
        assertTrue(headerPref.isVisible());
        assertNotNull(headerPref.getOnPreferenceClickListener());
        assertEquals(View.GONE, searchBox.getVisibility());

        // Switch to multi-column: header hidden, listener removed, searchBox visible in toolbar.
        mUseMultiColumn = true;
        mCoordinator.onHeaderLayoutUpdated();
        ShadowLooper.idleMainLooper();
        layoutRootView();

        assertFalse(headerPref.isVisible());
        assertNull(headerPref.getOnPreferenceClickListener());
        assertEquals(View.VISIBLE, searchBox.getVisibility());
        assertEquals(mToolbar, searchBox.getParent());

        // Switch back to single-column: header visible, listener re-attached, app-bar box GONE.
        mUseMultiColumn = false;
        mCoordinator.onHeaderLayoutUpdated();
        ShadowLooper.idleMainLooper();
        layoutRootView();

        assertTrue(headerPref.isVisible());
        assertNotNull(headerPref.getOnPreferenceClickListener());
        assertEquals(View.GONE, searchBox.getVisibility());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void testRecreation_ignoresDetachedGetMainSettingsAndConfiguresAttachedFragment() {
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);

        // Simulate activity recreation: getMainSettings() returns a detached MainSettings
        // instance while the restored HeaderTestMainSettings is attached in
        // R.id.preferences_header.
        MainSettings detachedMainSettings = mock(MainSettings.class);
        when(mMultiColumnSettings.getMainSettings()).thenReturn(detachedMainSettings);

        HeaderTestMainSettings attachedMainSettings =
                attachHeaderTestMainSettings(
                        mActivity.getSupportFragmentManager(), R.id.preferences_header, mProfile);

        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();
        layoutRootView();

        Preference headerPref =
                attachedMainSettings.findPreference(MainSettings.PREF_SEARCH_HEADER);
        assertTrue(headerPref.isVisible());
        assertNotNull(headerPref.getOnPreferenceClickListener());
        verify(detachedMainSettings, never()).setSearchHeaderClickListener(any());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void testSingleColumnFlagOff_keepsHeaderAbsentAndAppBarSearchBoxVisible() {
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);
        HeaderTestMainSettings mainSettings =
                attachHeaderTestMainSettings(
                        mActivity.getSupportFragmentManager(), R.id.preferences_header, mProfile);

        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();
        layoutRootView();

        View searchBox = mActivity.findViewById(R.id.search_box);
        assertNull(mainSettings.findPreference(MainSettings.PREF_SEARCH_HEADER));
        assertEquals(View.VISIBLE, searchBox.getVisibility());
        assertNull(mActivity.findViewById(R.id.search_lens_button));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void testShownInTab_routesAccessibilityFocusToHeaderRowNeverGoneSearchBox() {
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);
        SlidingPaneLayout.PanelSlideListener[] capturedListener =
                new SlidingPaneLayout.PanelSlideListener[1];
        SlidingPaneLayout slidingPane =
                new SlidingPaneLayout(mActivity) {
                    @Override
                    public void addPanelSlideListener(PanelSlideListener listener) {
                        capturedListener[0] = listener;
                        super.addPanelSlideListener(listener);
                    }
                };
        when(mMultiColumnSettings.getSlidingPaneLayoutOrNull()).thenReturn(slidingPane);
        HeaderTestMainSettings mainSettings =
                attachHeaderTestMainSettings(
                        mActivity.getSupportFragmentManager(), R.id.preferences_header, mProfile);

        mCoordinator = createCoordinator(/* shownInTab= */ true);
        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();
        layoutRootView();

        View searchBox = mActivity.findViewById(R.id.search_box);
        View detailPane = mActivity.findViewById(R.id.preferences_detail);
        RecyclerView list = mainSettings.getListView();
        View headerRow = list.getLayoutManager().findViewByPosition(0);

        boolean[] searchBoxFocused = new boolean[1];
        boolean[] headerRowFocused = new boolean[1];
        searchBox.setAccessibilityDelegate(
                new View.AccessibilityDelegate() {
                    @Override
                    public boolean performAccessibilityAction(
                            View host, int action, @Nullable Bundle args) {
                        if (action == AccessibilityNodeInfo.ACTION_ACCESSIBILITY_FOCUS) {
                            searchBoxFocused[0] = true;
                        }
                        return super.performAccessibilityAction(host, action, args);
                    }
                });
        headerRow.setAccessibilityDelegate(
                new View.AccessibilityDelegate() {
                    @Override
                    public boolean performAccessibilityAction(
                            View host, int action, @Nullable Bundle args) {
                        if (action == AccessibilityNodeInfo.ACTION_ACCESSIBILITY_FOCUS) {
                            headerRowFocused[0] = true;
                        }
                        return super.performAccessibilityAction(host, action, args);
                    }
                });

        capturedListener[0].onPanelClosed(detailPane);
        assertTrue(headerRowFocused[0]);
        assertFalse(searchBoxFocused[0]);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void testSetSearchBoxCollapsed_whenCollapsibleSearchBoxDisabled_isNoOp() {
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);

        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        View searchBox = mActivity.findViewById(R.id.search_box);
        mCoordinator.setSearchBoxCollapsed(/* collapsed= */ true);
        assertEquals(View.VISIBLE, searchBox.getVisibility());
        assertNull(mActivity.findViewById(R.id.search_lens_button));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void testSetSearchBoxCollapsed_updatesLensButtonAndResetsOnEnterSearch() {
        SettingsIndexDataHolder.getForProfile(mProfile).resetNeedsIndexing();
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);

        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        View searchBox = mActivity.findViewById(R.id.search_box);
        View lensButton = mActivity.findViewById(R.id.search_lens_button);
        View queryContainer = mActivity.findViewById(R.id.search_query_container);

        mCoordinator.setSearchBoxCollapsed(/* collapsed= */ true);
        assertEquals(View.VISIBLE, lensButton.getVisibility());

        lensButton.performClick();
        ShadowLooper.idleMainLooper();

        assertEquals(View.GONE, lensButton.getVisibility());
        assertEquals(View.GONE, searchBox.getVisibility());
        assertEquals(View.VISIBLE, queryContainer.getVisibility());
        assertTrue(mCoordinator.isSearchOpen());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void testSearchBoxCollapsed_onSlideStateUpdated_preservesOnMainAndResetsOnSub() {
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);

        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        View searchBox = mActivity.findViewById(R.id.search_box);
        View lensButton = mActivity.findViewById(R.id.search_lens_button);
        mCoordinator.setSearchBoxCollapsed(/* collapsed= */ true);
        assertEquals(View.VISIBLE, lensButton.getVisibility());

        // Updating slide state while still on main settings preserves the collapsed state.
        mCoordinator.onSlideStateUpdated(0);
        assertEquals(View.VISIBLE, lensButton.getVisibility());

        // Open detail pane (sub-settings) in single-column mode -> resets collapsed state.
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(true);
        mCoordinator.onSlideStateUpdated(0);
        assertEquals(View.GONE, lensButton.getVisibility());
        assertEquals(View.GONE, searchBox.getVisibility());

        // Attempting to collapse while on a sub-setting (canCollapseSearchBox() == false) is a
        // no-op.
        mCoordinator.setSearchBoxCollapsed(/* collapsed= */ true);
        assertEquals(View.GONE, lensButton.getVisibility());
        assertEquals(View.GONE, searchBox.getVisibility());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void testSearchBoxCollapsed_panelSlideAndLayoutSwitchAndDestroy_resetsState() {
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);
        SlidingPaneLayout.PanelSlideListener[] capturedListener =
                new SlidingPaneLayout.PanelSlideListener[1];
        SlidingPaneLayout slidingPane =
                new SlidingPaneLayout(mActivity) {
                    @Override
                    public void addPanelSlideListener(PanelSlideListener listener) {
                        capturedListener[0] = listener;
                        super.addPanelSlideListener(listener);
                    }
                };
        when(mMultiColumnSettings.getSlidingPaneLayoutOrNull()).thenReturn(slidingPane);

        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();

        SlidingPaneLayout.PanelSlideListener slideListener = capturedListener[0];
        assertNotNull(slideListener);

        View searchBox = mActivity.findViewById(R.id.search_box);
        View lensButton = mActivity.findViewById(R.id.search_lens_button);
        View detailPane = mActivity.findViewById(R.id.preferences_detail);

        // 1. Opening the detail pane via SlidingPaneLayout listener (showUiInSingleColumn(false))
        // resets the collapsed state.
        mCoordinator.setSearchBoxCollapsed(/* collapsed= */ true);
        assertEquals(View.VISIBLE, lensButton.getVisibility());
        slideListener.onPanelOpened(detailPane);
        assertEquals(View.GONE, lensButton.getVisibility());
        assertEquals(View.GONE, searchBox.getVisibility());

        // 2. Switching to multi-column layout (switchSearchUiLayout) resets the collapsed state,
        // and attempting to collapse in multi-column mode is a no-op.
        slideListener.onPanelClosed(detailPane);
        mCoordinator.setSearchBoxCollapsed(/* collapsed= */ true);
        assertEquals(View.VISIBLE, lensButton.getVisibility());
        mUseMultiColumn = true;
        mCoordinator.onHeaderLayoutUpdated();
        ShadowLooper.idleMainLooper();
        assertEquals(View.GONE, lensButton.getVisibility());
        assertEquals(View.VISIBLE, searchBox.getVisibility());
        mCoordinator.setSearchBoxCollapsed(/* collapsed= */ true);
        assertEquals(View.GONE, lensButton.getVisibility());
        assertEquals(View.VISIBLE, searchBox.getVisibility());

        // 3. Switching back to single-column, collapsing, and calling destroy() resets lens button.
        mUseMultiColumn = false;
        mCoordinator.onHeaderLayoutUpdated();
        ShadowLooper.idleMainLooper();
        mCoordinator.setSearchBoxCollapsed(/* collapsed= */ true);
        assertEquals(View.VISIBLE, lensButton.getVisibility());
        mCoordinator.destroy();
        assertEquals(View.GONE, lensButton.getVisibility());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void testSingleColumnFlagOn_scrollsHeaderAndTogglesLensButton() {
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);
        HeaderTestMainSettings mainSettings =
                attachHeaderTestMainSettings(
                        mActivity.getSupportFragmentManager(), R.id.preferences_header, mProfile);

        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();
        layoutRootView();

        View searchBox = mActivity.findViewById(R.id.search_box);
        View lensButton = mActivity.findViewById(R.id.search_lens_button);
        RecyclerView list = mainSettings.getListView();

        assertTrue(mainSettings.findPreference(MainSettings.PREF_SEARCH_HEADER).isVisible());
        assertEquals(View.GONE, searchBox.getVisibility());
        assertEquals(View.GONE, lensButton.getVisibility());

        View item = list.getLayoutManager().findViewByPosition(0);
        View pill = item.findViewById(R.id.search_header_box);
        int visibleTop = list.getClipToPadding() ? list.getPaddingTop() : 0;
        int collapseThreshold = item.getTop() + pill.getBottom() - visibleTop;
        assertTrue(collapseThreshold > 1);

        // Scrolling by collapseThreshold - 1 keeps 1px of the pill visible -> lens stays hidden.
        list.scrollBy(0, collapseThreshold - 1);
        assertFalse(SettingsSearchCoordinator.isHeaderScrolledAway(list));
        assertEquals(View.GONE, lensButton.getVisibility());

        // Scrolling 2px more pushes the pill completely past visibleTop -> lens becomes visible.
        list.scrollBy(0, 2);
        assertTrue(SettingsSearchCoordinator.isHeaderScrolledAway(list));
        assertEquals(View.VISIBLE, lensButton.getVisibility());

        // Scrolling back to the top hides the lens button.
        list.scrollBy(0, -(collapseThreshold + 100));
        assertFalse(SettingsSearchCoordinator.isHeaderScrolledAway(list));
        assertEquals(View.GONE, lensButton.getVisibility());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void testSearchHeaderSnapDelta_snapsPartiallyHiddenPillToNearestEdge() {
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);
        HeaderTestMainSettings mainSettings =
                attachHeaderTestMainSettings(
                        mActivity.getSupportFragmentManager(), R.id.preferences_header, mProfile);

        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();
        layoutRootView();

        RecyclerView list = mainSettings.getListView();
        View item = list.getLayoutManager().findViewByPosition(0);
        View pill = item.findViewById(R.id.search_header_box);
        int visibleTop = list.getClipToPadding() ? list.getPaddingTop() : 0;
        int pillTop = item.getTop() + pill.getTop();
        int pillHeight = pill.getHeight();
        assertTrue(pillHeight > 4);

        // Fully visible: no snap.
        list.scrollBy(0, pillTop - visibleTop);
        assertEquals(0, SettingsSearchCoordinator.getSearchHeaderSnapDelta(list));

        // Less than half hidden: snap back down to fully shown.
        int smallHide = pillHeight / 4;
        list.scrollBy(0, smallHide);
        assertEquals(-smallHide, SettingsSearchCoordinator.getSearchHeaderSnapDelta(list));

        // More than half hidden: snap up to fully hidden.
        int largeHide = pillHeight * 3 / 4;
        list.scrollBy(0, largeHide - smallHide);
        assertEquals(
                pillHeight - largeHide, SettingsSearchCoordinator.getSearchHeaderSnapDelta(list));

        // Fully hidden: no snap.
        list.scrollBy(0, pillHeight - largeHide);
        assertEquals(0, SettingsSearchCoordinator.getSearchHeaderSnapDelta(list));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void testSingleColumnFlagOn_adapterSwap_resyncsCollapsedState() {
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);
        HeaderTestMainSettings mainSettings =
                attachHeaderTestMainSettings(
                        mActivity.getSupportFragmentManager(), R.id.preferences_header, mProfile);

        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();
        layoutRootView();

        RecyclerView list = mainSettings.getListView();
        list.scrollBy(0, 300);
        assertTrue(SettingsSearchCoordinator.isHeaderScrolledAway(list));
        assertTrue(mCoordinator.isSearchLensButtonVisibleForTesting());

        // Swapping the adapter resets the RecyclerView layout to position 0 (unscrolled), which
        // must re-sync the collapsed state to false.
        var adapter = list.getAdapter();
        list.setAdapter(null);
        list.setAdapter(adapter);
        layoutRootView();
        ShadowLooper.idleMainLooper();

        assertFalse(SettingsSearchCoordinator.isHeaderScrolledAway(list));
        assertFalse(mCoordinator.isSearchLensButtonVisibleForTesting());

        // Scrolling down after the adapter swap must collapse and show the lens button again.
        list.scrollBy(0, 300);
        assertTrue(SettingsSearchCoordinator.isHeaderScrolledAway(list));
        assertTrue(mCoordinator.isSearchLensButtonVisibleForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void testEnterSearchFromLens_resetsLensAndResyncsOnPanelClosed() {
        SettingsIndexDataHolder.getForProfile(mProfile).resetNeedsIndexing();
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);
        SlidingPaneLayout.PanelSlideListener[] capturedListener =
                new SlidingPaneLayout.PanelSlideListener[1];
        SlidingPaneLayout slidingPane =
                new SlidingPaneLayout(mActivity) {
                    @Override
                    public void addPanelSlideListener(PanelSlideListener listener) {
                        capturedListener[0] = listener;
                        super.addPanelSlideListener(listener);
                    }
                };
        when(mMultiColumnSettings.getSlidingPaneLayoutOrNull()).thenReturn(slidingPane);
        HeaderTestMainSettings mainSettings =
                attachHeaderTestMainSettings(
                        mActivity.getSupportFragmentManager(), R.id.preferences_header, mProfile);

        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();
        layoutRootView();

        View lensButton = mActivity.findViewById(R.id.search_lens_button);
        View detailPane = mActivity.findViewById(R.id.preferences_detail);
        RecyclerView list = mainSettings.getListView();

        // Scroll down so lens shows, then tap lens -> enters search and resets lens to GONE.
        list.scrollBy(0, 300);
        assertEquals(View.VISIBLE, lensButton.getVisibility());
        lensButton.performClick();
        ShadowLooper.idleMainLooper();
        assertTrue(mCoordinator.isSearchOpen());
        assertEquals(View.GONE, lensButton.getVisibility());

        // Close detail pane -> re-syncs from scrolled list position and shows lens again.
        capturedListener[0].onPanelClosed(detailPane);
        ShadowLooper.idleMainLooper();
        assertFalse(mCoordinator.isSearchOpen());
        assertEquals(View.VISIBLE, lensButton.getVisibility());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void testRecreation_observesAttachedFragmentScrollAndIgnoresDetachedListView() {
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);

        MainSettings detachedMainSettings = mock(MainSettings.class);
        when(mMultiColumnSettings.getMainSettings()).thenReturn(detachedMainSettings);

        HeaderTestMainSettings attachedMainSettings =
                attachHeaderTestMainSettings(
                        mActivity.getSupportFragmentManager(), R.id.preferences_header, mProfile);

        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();
        layoutRootView();
        attachedMainSettings.getListView().scrollBy(0, 300);

        View lensButton = mActivity.findViewById(R.id.search_lens_button);
        assertEquals(View.VISIBLE, lensButton.getVisibility());
        verify(detachedMainSettings, never()).setSearchHeaderClickListener(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void testDestroy_removesListenerHidesLensAndCancelsPostedSync() {
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);
        SlidingPaneLayout.PanelSlideListener[] capturedListener =
                new SlidingPaneLayout.PanelSlideListener[1];
        SlidingPaneLayout slidingPane =
                new SlidingPaneLayout(mActivity) {
                    @Override
                    public void addPanelSlideListener(PanelSlideListener listener) {
                        capturedListener[0] = listener;
                        super.addPanelSlideListener(listener);
                    }
                };
        when(mMultiColumnSettings.getSlidingPaneLayoutOrNull()).thenReturn(slidingPane);
        HeaderTestMainSettings mainSettings =
                attachHeaderTestMainSettings(
                        mActivity.getSupportFragmentManager(), R.id.preferences_header, mProfile);

        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();
        layoutRootView();

        View lensButton = mActivity.findViewById(R.id.search_lens_button);
        View detailPane = mActivity.findViewById(R.id.preferences_detail);
        RecyclerView list = mainSettings.getListView();

        list.scrollBy(0, 300);
        assertEquals(View.VISIBLE, lensButton.getVisibility());

        // Queue a posted sync via onPanelClosed, then immediately destroy before looper idles.
        capturedListener[0].onPanelClosed(detailPane);
        mCoordinator.destroy();
        assertEquals(View.GONE, lensButton.getVisibility());

        ShadowLooper.idleMainLooper();
        list.scrollBy(0, 200);
        assertEquals(View.GONE, lensButton.getVisibility());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void testShownInTab_whenCollapsed_routesAccessibilityFocusToLensButton() {
        setUpMultiColumnSettings();
        mUseMultiColumn = false;
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);
        SlidingPaneLayout.PanelSlideListener[] capturedListener =
                new SlidingPaneLayout.PanelSlideListener[1];
        SlidingPaneLayout slidingPane =
                new SlidingPaneLayout(mActivity) {
                    @Override
                    public void addPanelSlideListener(PanelSlideListener listener) {
                        capturedListener[0] = listener;
                        super.addPanelSlideListener(listener);
                    }
                };
        when(mMultiColumnSettings.getSlidingPaneLayoutOrNull()).thenReturn(slidingPane);
        HeaderTestMainSettings mainSettings =
                attachHeaderTestMainSettings(
                        mActivity.getSupportFragmentManager(), R.id.preferences_header, mProfile);

        mCoordinator = createCoordinator(/* shownInTab= */ true);
        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();
        layoutRootView();

        View searchBox = mActivity.findViewById(R.id.search_box);
        View lensButton = mActivity.findViewById(R.id.search_lens_button);
        View detailPane = mActivity.findViewById(R.id.preferences_detail);
        RecyclerView list = mainSettings.getListView();
        View headerRow = list.getLayoutManager().findViewByPosition(0);

        boolean[] searchBoxFocused = new boolean[1];
        boolean[] lensFocused = new boolean[1];
        boolean[] headerRowFocused = new boolean[1];
        searchBox.setAccessibilityDelegate(
                new View.AccessibilityDelegate() {
                    @Override
                    public boolean performAccessibilityAction(
                            View host, int action, @Nullable Bundle args) {
                        if (action == AccessibilityNodeInfo.ACTION_ACCESSIBILITY_FOCUS) {
                            searchBoxFocused[0] = true;
                        }
                        return super.performAccessibilityAction(host, action, args);
                    }
                });
        lensButton.setAccessibilityDelegate(
                new View.AccessibilityDelegate() {
                    @Override
                    public boolean performAccessibilityAction(
                            View host, int action, @Nullable Bundle args) {
                        if (action == AccessibilityNodeInfo.ACTION_ACCESSIBILITY_FOCUS) {
                            lensFocused[0] = true;
                        }
                        return super.performAccessibilityAction(host, action, args);
                    }
                });
        headerRow.setAccessibilityDelegate(
                new View.AccessibilityDelegate() {
                    @Override
                    public boolean performAccessibilityAction(
                            View host, int action, @Nullable Bundle args) {
                        if (action == AccessibilityNodeInfo.ACTION_ACCESSIBILITY_FOCUS) {
                            headerRowFocused[0] = true;
                        }
                        return super.performAccessibilityAction(host, action, args);
                    }
                });

        list.scrollBy(0, 300);
        assertEquals(View.VISIBLE, lensButton.getVisibility());
        capturedListener[0].onPanelClosed(detailPane);
        assertTrue(lensFocused[0]);
        assertFalse(headerRowFocused[0]);
        assertFalse(searchBoxFocused[0]);
    }

    /** Captures the transition passed to {@link TransitionManager#beginDelayedTransition}. */
    @Implements(TransitionManager.class)
    public static class ShadowTransitionManagerForCancel {
        private static @Nullable Transition sLastTransition;

        @Implementation
        protected static void beginDelayedTransition(ViewGroup sceneRoot, Transition transition) {
            sLastTransition = transition;
        }

        static void cancelLastTransition() {
            assertNotNull(sLastTransition);
            ReflectionHelpers.callInstanceMethod(sLastTransition, "cancel");
        }

        static void reset() {
            sLastTransition = null;
        }
    }

    private SlidingPaneLayout.PanelSlideListener setUpSingleColumnWithSlideListener(
            boolean layOutRootView) {
        SettingsIndexDataHolder.getForProfile(mProfile).resetNeedsIndexing();
        FragmentManager childFragmentManager = mActivity.getSupportFragmentManager();
        when(mMultiColumnSettings.getChildFragmentManagerOrNull()).thenReturn(childFragmentManager);
        mUseMultiColumn = false;
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);

        SlidingPaneLayout.PanelSlideListener[] capturedListener =
                new SlidingPaneLayout.PanelSlideListener[1];
        SlidingPaneLayout slidingPane =
                new SlidingPaneLayout(mActivity) {
                    @Override
                    public void addPanelSlideListener(PanelSlideListener listener) {
                        capturedListener[0] = listener;
                        super.addPanelSlideListener(listener);
                    }
                };
        when(mMultiColumnSettings.getView()).thenReturn(slidingPane);
        when(mMultiColumnSettings.requireView()).thenReturn(slidingPane);
        when(mMultiColumnSettings.getSlidingPaneLayout()).thenReturn(slidingPane);
        when(mMultiColumnSettings.getSlidingPaneLayoutOrNull()).thenReturn(slidingPane);

        mCoordinator.initializeSearchUi(null);
        ShadowLooper.idleMainLooper();
        if (layOutRootView) {
            layoutRootView();
            ShadowLooper.idleMainLooper();
        }
        assertNotNull(capturedListener[0]);
        return capturedListener[0];
    }

    @Test
    @DisableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void testShowUiInSingleColumn_animatedTransition_guardsClickAndRestoresOnEnd() {
        View decor = mActivity.getWindow().getDecorView();
        mActivity.getWindowManager().addView(decor, mActivity.getWindow().getAttributes());
        ViewGroup rootView = mActivity.findViewById(R.id.settings_activity);
        try {
            SlidingPaneLayout.PanelSlideListener slideListener =
                    setUpSingleColumnWithSlideListener(/* layOutRootView= */ true);
            View searchBox = mActivity.findViewById(R.id.search_box);
            View detailPane = mActivity.findViewById(R.id.preferences_detail);

            // Hide search box and let the hide transition settle.
            slideListener.onPanelOpened(detailPane);
            rootView.getViewTreeObserver().dispatchOnPreDraw();
            ShadowLooper.idleMainLooper(1, TimeUnit.SECONDS);
            assertEquals(View.GONE, searchBox.getVisibility());

            // Show search box: transitioning guard blocks readiness and clicks until transition
            // end.
            slideListener.onPanelClosed(detailPane);
            assertEquals(View.VISIBLE, searchBox.getVisibility());
            assertFalse(mCoordinator.isSearchBoxReadyForTesting());
            searchBox.performClick();
            assertFalse(mCoordinator.isSearchOpen());

            rootView.getViewTreeObserver().dispatchOnPreDraw();
            assertFalse(mCoordinator.isSearchBoxReadyForTesting());
            searchBox.performClick();
            assertFalse(mCoordinator.isSearchOpen());

            // Completing the transition clears the flag and restores the click listener.
            ShadowLooper.idleMainLooper(1, TimeUnit.SECONDS);
            assertTrue(mCoordinator.isSearchBoxReadyForTesting());
            searchBox.performClick();
            assertTrue(mCoordinator.isSearchOpen());
        } finally {
            TransitionManager.endTransitions(rootView);
            mActivity.getWindowManager().removeViewImmediate(decor);
        }
    }

    @Test
    @DisableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void
            testShowUiInSingleColumn_reentrantWhileTransitioning_endsTransitionAndRestoresClick() {
        View decor = mActivity.getWindow().getDecorView();
        mActivity.getWindowManager().addView(decor, mActivity.getWindow().getAttributes());
        ViewGroup rootView = mActivity.findViewById(R.id.settings_activity);
        try {
            SlidingPaneLayout.PanelSlideListener slideListener =
                    setUpSingleColumnWithSlideListener(/* layOutRootView= */ true);
            View searchBox = mActivity.findViewById(R.id.search_box);
            View detailPane = mActivity.findViewById(R.id.preferences_detail);

            // 1. Re-entrant show mid-animation ends the running hide transition and keeps the box
            // visible after the looper advances.
            slideListener.onPanelOpened(detailPane);
            rootView.getViewTreeObserver().dispatchOnPreDraw();
            assertFalse(mCoordinator.isSearchBoxReadyForTesting());

            slideListener.onPanelClosed(detailPane);
            assertEquals(View.VISIBLE, searchBox.getVisibility());
            assertTrue(mCoordinator.isSearchBoxReadyForTesting());

            ShadowLooper.idleMainLooper(1, TimeUnit.SECONDS);
            assertEquals(View.VISIBLE, searchBox.getVisibility());
            assertTrue(mCoordinator.isSearchBoxReadyForTesting());

            // 2. Re-entrant show before pre-draw cancels the pending hide transition (where
            // onTransitionEnd never fires), clears the flag, and restores the click listener.
            slideListener.onPanelOpened(detailPane);
            slideListener.onPanelClosed(detailPane);
            assertEquals(View.VISIBLE, searchBox.getVisibility());
            assertTrue(mCoordinator.isSearchBoxReadyForTesting());

            // Subsequent pre-draw and looper idle must not re-wedge the flag or hide the box.
            rootView.getViewTreeObserver().dispatchOnPreDraw();
            ShadowLooper.idleMainLooper(1, TimeUnit.SECONDS);
            assertEquals(View.VISIBLE, searchBox.getVisibility());
            assertTrue(mCoordinator.isSearchBoxReadyForTesting());
            searchBox.performClick();
            assertTrue(mCoordinator.isSearchOpen());
        } finally {
            TransitionManager.endTransitions(rootView);
            mActivity.getWindowManager().removeViewImmediate(decor);
        }
    }

    @Test
    @DisableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void testShowUiInSingleColumn_beforeParentLaidOut_skipsTransitionAndRestoresClick() {
        SlidingPaneLayout.PanelSlideListener slideListener =
                setUpSingleColumnWithSlideListener(/* layOutRootView= */ false);
        ViewGroup rootView = mActivity.findViewById(R.id.settings_activity);
        View appBar = mActivity.findViewById(R.id.app_bar_layout);
        // Lay out only app_bar_layout so width is initialized while parentView is not laid out.
        appBar.measure(
                View.MeasureSpec.makeMeasureSpec(1000, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(100, View.MeasureSpec.EXACTLY));
        appBar.layout(0, 0, 1000, 100);
        mCoordinator.updateSingleColumnSearchUiWidth();
        assertFalse(rootView.isLaidOut());

        View searchBox = mActivity.findViewById(R.id.search_box);
        View detailPane = mActivity.findViewById(R.id.preferences_detail);

        // Hide directly (leaving mIsSearchBoxTransitioning false) and clear the click listener so
        // only !parentView.isLaidOut() routes onPanelClosed() into the non-animated else path.
        searchBox.setVisibility(View.GONE);
        searchBox.setOnClickListener(null);
        slideListener.onPanelClosed(detailPane);
        assertEquals(View.VISIBLE, searchBox.getVisibility());
        searchBox.performClick();
        assertTrue(mCoordinator.isSearchOpen());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    @Config(shadows = {ShadowTransitionManagerForCancel.class})
    public void testShowUiInSingleColumn_onTransitionCancel_clearsFlagAndRestoresClick() {
        View decor = mActivity.getWindow().getDecorView();
        mActivity.getWindowManager().addView(decor, mActivity.getWindow().getAttributes());
        try {
            SlidingPaneLayout.PanelSlideListener slideListener =
                    setUpSingleColumnWithSlideListener(/* layOutRootView= */ true);
            View searchBox = mActivity.findViewById(R.id.search_box);
            View detailPane = mActivity.findViewById(R.id.preferences_detail);

            searchBox.setVisibility(View.GONE);
            slideListener.onPanelClosed(detailPane);
            assertEquals(View.VISIBLE, searchBox.getVisibility());
            assertFalse(mCoordinator.isSearchBoxReadyForTesting());
            searchBox.performClick();
            assertFalse(mCoordinator.isSearchOpen());

            ShadowTransitionManagerForCancel.cancelLastTransition();
            assertTrue(mCoordinator.isSearchBoxReadyForTesting());
            searchBox.performClick();
            assertTrue(mCoordinator.isSearchOpen());
        } finally {
            ShadowTransitionManagerForCancel.reset();
            mActivity.getWindowManager().removeViewImmediate(decor);
        }
    }

    @Test
    @DisableFeatures(ChromeFeatureList.SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX)
    public void testIsSearchBoxReadyForTesting_falseWhileSlidingInSingleColumn() {
        View decor = mActivity.getWindow().getDecorView();
        mActivity.getWindowManager().addView(decor, mActivity.getWindow().getAttributes());
        try {
            setUpSingleColumnWithSlideListener(/* layOutRootView= */ true);
            View searchBox = mActivity.findViewById(R.id.search_box);
            assertEquals(View.VISIBLE, searchBox.getVisibility());
            assertTrue(mCoordinator.isSearchBoxReadyForTesting());

            mCoordinator.onSlideStateUpdated(MultiColumnSettings.SlideState.CLOSING);
            assertEquals(View.VISIBLE, searchBox.getVisibility());
            assertFalse(mCoordinator.isSearchBoxReadyForTesting());

            mCoordinator.onSlideStateUpdated(MultiColumnSettings.SlideState.OPENING);
            assertFalse(mCoordinator.isSearchBoxReadyForTesting());

            mCoordinator.onSlideStateUpdated(MultiColumnSettings.SlideState.OPENED);
            assertFalse(mCoordinator.isSearchBoxReadyForTesting());

            mCoordinator.onSlideStateUpdated(MultiColumnSettings.SlideState.CLOSED);
            assertTrue(mCoordinator.isSearchBoxReadyForTesting());
        } finally {
            mActivity.getWindowManager().removeViewImmediate(decor);
        }
    }
}
