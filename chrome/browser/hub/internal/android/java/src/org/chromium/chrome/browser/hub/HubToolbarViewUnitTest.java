// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.hub;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyFloat;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.hub.HubColorMixer.COLOR_MIXER;
import static org.chromium.chrome.browser.hub.HubToolbarProperties.APPLY_DELAY_FOR_SEARCH_BOX_ANIMATION;
import static org.chromium.chrome.browser.hub.HubToolbarProperties.CLOSE_BUTTON_VISIBLE;
import static org.chromium.chrome.browser.hub.HubToolbarProperties.HAIRLINE_VISIBILITY;
import static org.chromium.chrome.browser.hub.HubToolbarProperties.HUB_SEARCH_ENABLED_STATE;
import static org.chromium.chrome.browser.hub.HubToolbarProperties.IS_INCOGNITO;
import static org.chromium.chrome.browser.hub.HubToolbarProperties.MANUAL_SEARCH_BOX_ANIMATION;
import static org.chromium.chrome.browser.hub.HubToolbarProperties.MENU_BUTTON_VISIBLE;
import static org.chromium.chrome.browser.hub.HubToolbarProperties.PANE_BUTTON_LOOKUP_CALLBACK;
import static org.chromium.chrome.browser.hub.HubToolbarProperties.PANE_SWITCHER_BUTTON_DATA;
import static org.chromium.chrome.browser.hub.HubToolbarProperties.PANE_SWITCHER_INDEX;
import static org.chromium.chrome.browser.hub.HubToolbarProperties.SEARCH_BOX_TRANSITION_IS_INCOGNITO;
import static org.chromium.chrome.browser.hub.HubToolbarProperties.SEARCH_BOX_TRANSITION_OFFSET;
import static org.chromium.chrome.browser.hub.HubToolbarProperties.SEARCH_BOX_VISIBILITY_FRACTION;
import static org.chromium.chrome.browser.hub.HubToolbarProperties.SEARCH_BOX_VISIBLE;
import static org.chromium.chrome.browser.hub.HubToolbarProperties.SEARCH_LISTENER;
import static org.chromium.chrome.browser.hub.HubToolbarProperties.SEARCH_LOUPE_VISIBLE;

import android.animation.Animator;
import android.animation.AnimatorSet;
import android.animation.ObjectAnimator;
import android.app.Activity;
import android.content.res.ColorStateList;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.view.LayoutInflater;
import android.view.View;
import android.view.View.MeasureSpec;
import android.view.accessibility.AccessibilityNodeInfo;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

import androidx.annotation.ColorInt;
import androidx.core.content.ContextCompat;

import com.google.android.material.color.MaterialColors;
import com.google.android.material.tabs.TabLayout;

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
import org.robolectric.ParameterizedRobolectricTestRunner;
import org.robolectric.ParameterizedRobolectricTestRunner.Parameter;
import org.robolectric.ParameterizedRobolectricTestRunner.Parameters;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.GraphicsMode;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRule;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.hub.HubToolbarProperties.PaneButtonLookup;
import org.chromium.chrome.browser.toolbar.menu_button.MenuButton;
import org.chromium.chrome.browser.ui.actions.button.DelegateButtonData;
import org.chromium.chrome.browser.ui.actions.button.DisplayButtonData;
import org.chromium.chrome.browser.ui.actions.button.FullButtonData;
import org.chromium.chrome.browser.ui.actions.button.ResourceButtonData;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collection;
import java.util.List;

/** Unit tests for {@link HubPaneHostView}. */
@RunWith(ParameterizedRobolectricTestRunner.class)
public class HubToolbarViewUnitTest {
    private static final int TOOLBAR_WIDTH_PX = 1000;
    private static final int TOOLBAR_HEIGHT_PX = 200;
    private static final int INDICATOR_BITMAP_SIZE_PX = 100;

    // All the tests in this file will run twice, once for isXrDevice=true and once for
    // isXrDevice=false. Expect all the tests with the same results on XR devices too.
    // The setup ensures the correct environment is configured for each run.
    @Parameters
    public static Collection<Object[]> data() {
        return Arrays.asList(new Object[][] {{true}, {false}});
    }

    @Parameter(0)
    public boolean mIsXrDevice;

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule public BaseRobolectricTestRule mBaseRule = new BaseRobolectricTestRule();

    private final CallbackHelper mOnButtonHelper = new CallbackHelper();
    @Mock Callback<PaneButtonLookup> mPaneButtonLookupCallback;
    @Mock private Pane mPane;
    @Mock private Canvas mCanvas;

    @Captor ArgumentCaptor<PaneButtonLookup> mPaneButtonLookupCaptor;

    private SettableMonotonicObservableSupplier<Pane> mFocusedPaneSupplier;
    private ActivityController<TestActivity> mActivityController;
    private Activity mActivity;
    private FrameLayout mToolbarContainer;
    private Button mActionButton;
    private TabLayout mPaneSwitcher;
    private LinearLayout mMenuButtonContainer;
    private MenuButton mMenuButtonWrapper;
    private View mSearchBox;
    private View mSearchLoupe;
    private TextView mSearchBoxText;
    private ImageView mHairline;
    private PropertyModel mPropertyModel;
    private HubColorMixer mColorMixer;

    @Before
    public void setUp() throws Exception {
        DeviceInfo.setIsXrForTesting(mIsXrDevice);

        mActivityController = Robolectric.buildActivity(TestActivity.class).setup();
        onActivity(mActivityController.get());
    }

    @After
    public void tearDown() {
        mActivityController.close();
    }

    private void onActivity(TestActivity activity) {
        mActivity = activity;
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);

        LayoutInflater inflater = LayoutInflater.from(mActivity);
        int layoutId = mIsXrDevice ? R.layout.hub_xr_toolbar_layout : R.layout.hub_toolbar_layout;
        mToolbarContainer = (FrameLayout) inflater.inflate(layoutId, null, false);
        mActionButton = mToolbarContainer.findViewById(R.id.toolbar_action_button);
        mPaneSwitcher = mToolbarContainer.findViewById(R.id.pane_switcher);
        mMenuButtonContainer = mToolbarContainer.findViewById(R.id.menu_button_container);
        mMenuButtonWrapper = mToolbarContainer.findViewById(R.id.menu_button_wrapper);
        mSearchBox = mToolbarContainer.findViewById(R.id.search_box);
        mSearchLoupe = mToolbarContainer.findViewById(R.id.search_loupe);
        mSearchBoxText = mToolbarContainer.findViewById(R.id.search_box_text);
        mHairline = mToolbarContainer.findViewById(R.id.toolbar_bottom_hairline);
        mActivity.setContentView(mToolbarContainer);

        mFocusedPaneSupplier = ObservableSuppliers.createMonotonic();
        mColorMixer =
                spy(
                        new HubColorMixerImpl(
                                mActivity,
                                ObservableSuppliers.alwaysTrue(),
                                mFocusedPaneSupplier,
                                ObservableSuppliers.alwaysNull()));
        mPropertyModel =
                new PropertyModel.Builder(HubToolbarProperties.ALL_KEYS)
                        .with(COLOR_MIXER, mColorMixer)
                        .build();
        PropertyModelChangeProcessor.create(
                mPropertyModel,
                mToolbarContainer.findViewById(R.id.hub_toolbar),
                HubToolbarViewBinder::bind);
        when(mPane.getColorScheme()).thenReturn(HubColorScheme.DEFAULT);
        mFocusedPaneSupplier.set(mPane);
    }

    @Test
    public void testGetHubSearchBoxTransitionAnimation_pinnedTabsEnabled_SquishAnimationEnabled() {
        HubToolbarView hubToolbarView = mToolbarContainer.findViewById(R.id.hub_toolbar);
        AnimatorSet animatorSet = hubToolbarView.getHubSearchBoxTransitionAnimation(true);
        ArrayList<Animator> animators = animatorSet.getChildAnimations();
        assertEquals(2, animators.size());
        boolean hasScaleY = false;
        for (Animator animator : animators) {
            if (animator instanceof ObjectAnimator objectAnimator) {
                if (objectAnimator.getPropertyName().equals("scaleY")) {
                    hasScaleY = true;
                }
            }
        }
        assertTrue(hasScaleY);
    }

    private FullButtonData makeTestButtonData() {
        DisplayButtonData displayButtonData =
                new ResourceButtonData(
                        R.string.button_new_tab, R.string.button_new_tab, R.drawable.ic_add_24dp);
        return new DelegateButtonData.Builder(displayButtonData)
                .setOnPress(view -> mOnButtonHelper.notifyCalled())
                .build();
    }

    @Test
    public void testPaneSwitcherVisibility() {
        mPropertyModel.set(PANE_SWITCHER_BUTTON_DATA, Arrays.asList());
        assertEquals(View.GONE, mPaneSwitcher.getVisibility());

        FullButtonData fullButtonData = makeTestButtonData();
        mPropertyModel.set(PANE_SWITCHER_BUTTON_DATA, Arrays.asList(fullButtonData));
        assertEquals(View.GONE, mPaneSwitcher.getVisibility());

        mPropertyModel.set(
                PANE_SWITCHER_BUTTON_DATA, Arrays.asList(fullButtonData, fullButtonData));
        assertEquals(View.VISIBLE, mPaneSwitcher.getVisibility());
    }

    @Test
    public void testPaneSwitcherCallback() {
        FullButtonData fullButtonData = makeTestButtonData();
        mPropertyModel.set(
                PANE_SWITCHER_BUTTON_DATA, Arrays.asList(fullButtonData, fullButtonData));
        assertEquals(0, mOnButtonHelper.getCallCount());

        mPropertyModel.set(PANE_SWITCHER_INDEX, 1);
        assertEquals(0, mOnButtonHelper.getCallCount());

        mPaneSwitcher.getTabAt(1).select();
        assertEquals(0, mOnButtonHelper.getCallCount());

        mPaneSwitcher.getTabAt(0).select();
        assertEquals(1, mOnButtonHelper.getCallCount());

        mPaneSwitcher.getTabAt(0).select();
        assertEquals(1, mOnButtonHelper.getCallCount());

        mPaneSwitcher.getTabAt(1).select();
        assertEquals(2, mOnButtonHelper.getCallCount());
    }

    @Test
    public void testPaneSwitcherScrollPosition() {
        HubToolbarView hubToolbarView = mToolbarContainer.findViewById(R.id.hub_toolbar);
        // Verify setPaneSwitcherScrollPosition executes cleanly without crash.
        hubToolbarView.setPaneSwitcherScrollPosition(0, 0.5f);
    }

    @Test
    public void testPaneSwitcherBlockTabSelectionCallback() {
        FullButtonData fullButtonData = makeTestButtonData();
        mPropertyModel.set(
                PANE_SWITCHER_BUTTON_DATA, Arrays.asList(fullButtonData, fullButtonData));
        HubToolbarView hubToolbarView = mToolbarContainer.findViewById(R.id.hub_toolbar);

        // When tab selection callback is blocked, tab.select() on an unselected tab should not
        // trigger onPress.
        hubToolbarView.setBlockTabSelectionCallback(true);
        mPaneSwitcher.getTabAt(0).select();
        assertEquals(0, mOnButtonHelper.getCallCount());

        // When unblocked, selecting tab triggers onPress normally.
        hubToolbarView.setBlockTabSelectionCallback(false);
        mPaneSwitcher.getTabAt(1).select();
        assertEquals(1, mOnButtonHelper.getCallCount());
    }

    @Test
    public void testPaneSwitcherContentDescription() {
        FullButtonData fullButtonData = makeTestButtonData();
        mPropertyModel.set(
                PANE_SWITCHER_BUTTON_DATA, Arrays.asList(fullButtonData, fullButtonData));

        assertEquals(
                fullButtonData.resolveContentDescription(mActivity),
                mPaneSwitcher.getTabAt(0).getContentDescription());
    }

    @Test
    public void testPaneSwitcherIndex() {
        FullButtonData fullButtonData = makeTestButtonData();
        List<FullButtonData> paneSwitcherButtonData = new ArrayList<>();
        paneSwitcherButtonData.add(fullButtonData);
        paneSwitcherButtonData.add(fullButtonData);

        mPropertyModel.set(PANE_SWITCHER_BUTTON_DATA, paneSwitcherButtonData);
        mPropertyModel.set(PANE_SWITCHER_INDEX, 0);
        assertEquals(0, mPaneSwitcher.getSelectedTabPosition());

        mPropertyModel.set(PANE_SWITCHER_INDEX, 1);
        assertEquals(1, mPaneSwitcher.getSelectedTabPosition());
    }

    @Test
    public void testSetPaneSwitcherButtonData_UpdatesExistingList() {
        // Set up initial button data with 2 buttons
        FullButtonData buttonData1 = makeTestButtonData();
        FullButtonData buttonData2 = makeTestButtonData();
        List<FullButtonData> initialButtonData = Arrays.asList(buttonData1, buttonData2);

        mPropertyModel.set(PANE_SWITCHER_BUTTON_DATA, initialButtonData);
        mPropertyModel.set(PANE_SWITCHER_INDEX, 0);

        // Verify initial state
        assertEquals(2, mPaneSwitcher.getTabCount());
        assertEquals(View.VISIBLE, mPaneSwitcher.getVisibility());

        // Create new button data with same size but different content
        DisplayButtonData newDisplayButtonData =
                new ResourceButtonData(
                        R.string.button_new_incognito_tab,
                        R.string.button_new_incognito_tab,
                        R.drawable.ic_incognito);
        FullButtonData newButtonData1 =
                new DelegateButtonData.Builder(newDisplayButtonData)
                        .setOnPress(view -> mOnButtonHelper.notifyCalled())
                        .build();
        FullButtonData newButtonData2 = makeTestButtonData();
        List<FullButtonData> updatedButtonData = Arrays.asList(newButtonData1, newButtonData2);

        // Update with new button data (should trigger updatePaneSwitcherButtonList)
        mPropertyModel.set(PANE_SWITCHER_BUTTON_DATA, updatedButtonData);

        // Verify the tab count remains the same (update, not rebuild)
        assertEquals(2, mPaneSwitcher.getTabCount());
        assertEquals(View.VISIBLE, mPaneSwitcher.getVisibility());

        // Verify the first tab was updated with new content description
        TabLayout.Tab firstTab = mPaneSwitcher.getTabAt(0);
        assertEquals(
                newButtonData1.resolveContentDescription(mActivity),
                firstTab.getContentDescription());

        // Create new button data with different size (should trigger buildPaneSwitcherButtonList)
        FullButtonData newButtonData3 = makeTestButtonData();
        List<FullButtonData> rebuiltButtonData =
                Arrays.asList(newButtonData1, newButtonData2, newButtonData3);

        // Update with different sized list (should trigger buildPaneSwitcherButtonList)
        mPropertyModel.set(PANE_SWITCHER_BUTTON_DATA, rebuiltButtonData);

        // Verify the tab count changed (rebuild occurred)
        assertEquals(3, mPaneSwitcher.getTabCount());
        assertEquals(View.VISIBLE, mPaneSwitcher.getVisibility());
    }

    @Test
    public void testMenuButtonWrapperVisibility() {
        mPropertyModel.set(MENU_BUTTON_VISIBLE, false);
        assertEquals(View.GONE, mMenuButtonWrapper.getVisibility());

        mPropertyModel.set(MENU_BUTTON_VISIBLE, true);
        assertEquals(View.VISIBLE, mMenuButtonWrapper.getVisibility());
    }

    @Test
    public void testCloseButtonVisibility() {
        View closeButton = mToolbarContainer.findViewById(R.id.toolbar_close_button);
        if (mIsXrDevice) {
            assertNull(closeButton);
            return;
        }

        assertEquals(View.GONE, closeButton.getVisibility());

        mPropertyModel.set(CLOSE_BUTTON_VISIBLE, true);
        assertEquals(View.VISIBLE, closeButton.getVisibility());

        mPropertyModel.set(CLOSE_BUTTON_VISIBLE, false);
        assertEquals(View.GONE, closeButton.getVisibility());
    }

    @Test
    public void testPaneButtonLookupCallback() {
        FullButtonData buttonData1 = makeTestButtonData();
        FullButtonData buttonData2 = makeTestButtonData();
        mPropertyModel.set(PANE_SWITCHER_BUTTON_DATA, Arrays.asList(buttonData1, buttonData2));
        mPropertyModel.set(PANE_BUTTON_LOOKUP_CALLBACK, mPaneButtonLookupCallback);

        verify(mPaneButtonLookupCallback).onResult(mPaneButtonLookupCaptor.capture());
        PaneButtonLookup lookup = mPaneButtonLookupCaptor.getValue();

        assertEquals(lookup.get(0), lookup.get(0));
        assertEquals(lookup.get(1), lookup.get(1));
        assertNotEquals(lookup.get(0), lookup.get(1));
    }

    @Test
    public void testSearchBoxVisibility() {
        // GONE by default (defined in the xml).
        assertEquals(View.GONE, mSearchBox.getVisibility());
        assertEquals(View.GONE, mSearchLoupe.getVisibility());
        mPropertyModel.set(SEARCH_BOX_VISIBLE, true);
        assertEquals(View.VISIBLE, mSearchBox.getVisibility());
        mPropertyModel.set(SEARCH_LOUPE_VISIBLE, true);
        assertEquals(View.VISIBLE, mSearchLoupe.getVisibility());
    }

    @Test
    public void testHairlineVisibility() {
        assertEquals(View.GONE, mHairline.getVisibility());

        mPropertyModel.set(HAIRLINE_VISIBILITY, true);
        assertEquals(View.VISIBLE, mHairline.getVisibility());

        mPropertyModel.set(HAIRLINE_VISIBILITY, false);
        assertEquals(View.GONE, mHairline.getVisibility());
    }

    @Test
    public void testSearchBoxListener() {
        CallbackHelper callbackHelper = new CallbackHelper();
        Runnable testListener =
                () -> {
                    callbackHelper.notifyCalled();
                };

        assertEquals(0, callbackHelper.getCallCount());
        mPropertyModel.set(SEARCH_LISTENER, testListener);
        mSearchBox.performClick();
        assertEquals(1, callbackHelper.getCallCount());
        mSearchLoupe.performClick();
        assertEquals(2, callbackHelper.getCallCount());
    }

    @Test
    public void testSearchBoxAccessibility_singleButtonLauncher() {
        mPropertyModel.set(SEARCH_LISTENER, () -> {});
        mPropertyModel.set(IS_INCOGNITO, false);

        AccessibilityNodeInfo nodeInfo = mSearchBox.createAccessibilityNodeInfo();
        assertEquals(Button.class.getName(), nodeInfo.getClassName());
        assertEquals(
                mActivity.getString(R.string.hub_search_empty_hint),
                mSearchBox.getContentDescription());
        assertFalse(mSearchBoxText.isClickable());
        assertFalse(mSearchBoxText.isLongClickable());
        assertFalse(mSearchBoxText.isFocusable());
        assertFalse(mSearchBoxText.isFocusableInTouchMode());
        assertNull(mSearchBoxText.getKeyListener());
        assertNull(mSearchBoxText.getMovementMethod());
        assertEquals(
                View.IMPORTANT_FOR_ACCESSIBILITY_NO, mSearchBoxText.getImportantForAccessibility());

        mPropertyModel.set(IS_INCOGNITO, true);
        assertEquals(
                mActivity.getString(R.string.hub_search_empty_hint_incognito),
                mSearchBox.getContentDescription());
    }

    @Test
    public void testUpdateIncognitoElements() {
        mPropertyModel.set(IS_INCOGNITO, true);
        assertEquals(
                mActivity.getString(R.string.hub_search_empty_hint_incognito),
                mSearchBoxText.getHint());

        mPropertyModel.set(IS_INCOGNITO, false);
        assertEquals(mActivity.getString(R.string.hub_search_empty_hint), mSearchBoxText.getHint());
    }

    @Test
    public void testUpdateIncognitoElements_delayedHintUsesLatestState() {
        mPropertyModel.set(APPLY_DELAY_FOR_SEARCH_BOX_ANIMATION, true);
        mPropertyModel.set(IS_INCOGNITO, true);
        mPropertyModel.set(APPLY_DELAY_FOR_SEARCH_BOX_ANIMATION, false);
        mPropertyModel.set(IS_INCOGNITO, false);

        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        assertEquals(mActivity.getString(R.string.hub_search_empty_hint), mSearchBoxText.getHint());
    }

    @Test
    public void testUpdateSearchBoxColorScheme() {
        forceSetColorScheme(HubColorScheme.INCOGNITO);
        assertEquals(
                ContextCompat.getColor(mActivity, R.color.default_text_color_secondary_light),
                mSearchBoxText.getCurrentHintTextColor());

        GradientDrawable backgroundDrawable = (GradientDrawable) mSearchBox.getBackground();
        assertEquals(
                ColorStateList.valueOf(
                        ContextCompat.getColor(
                                mActivity, R.color.gm3_baseline_surface_container_highest_dark)),
                backgroundDrawable.getColor());

        forceSetColorScheme(HubColorScheme.DEFAULT);
        assertEquals(
                MaterialColors.getColor(mActivity, R.attr.colorOnSurfaceVariant, "Test"),
                mSearchBoxText.getCurrentHintTextColor());
        assertEquals(
                ColorStateList.valueOf(SemanticColorUtils.getColorSurfaceContainerHigh(mActivity)),
                backgroundDrawable.getColor());
    }

    @Test
    public void testUpdateCloseButtonColorScheme() {
        if (mIsXrDevice) return;

        ImageView closeButton = mToolbarContainer.findViewById(R.id.toolbar_close_button);

        forceSetColorScheme(HubColorScheme.INCOGNITO);
        assertEquals(
                ColorStateList.valueOf(mActivity.getColor(R.color.default_icon_color_light)),
                closeButton.getImageTintList());

        forceSetColorScheme(HubColorScheme.DEFAULT);
        assertEquals(
                ColorStateList.valueOf(SemanticColorUtils.getDefaultIconColor(mActivity)),
                closeButton.getImageTintList());
    }

    @Test
    public void testHubSearchEnabledState() {
        mPropertyModel.set(HUB_SEARCH_ENABLED_STATE, false);
        assertFalse(mSearchBox.isEnabled());
        assertFalse(mSearchBoxText.isEnabled());
        assertFalse(mSearchLoupe.isEnabled());

        mPropertyModel.set(HUB_SEARCH_ENABLED_STATE, true);
        assertTrue(mSearchBox.isEnabled());
        assertTrue(mSearchBoxText.isEnabled());
        assertTrue(mSearchLoupe.isEnabled());
    }

    @Test
    public void testHubColorMixer_searchBoxEnabled() {
        // Possibly broken on XR devices.
        if (!HubUtils.isGtsUpdateEnabled()) return;

        verify(mColorMixer, times(12)).registerBlend(any());
    }

    @Test
    public void testSearchBoxVisibilityFraction_Squish() {
        HubToolbarView hubToolbarView = mToolbarContainer.findViewById(R.id.hub_toolbar);
        mPropertyModel.set(MANUAL_SEARCH_BOX_ANIMATION, true);
        hubToolbarView.setSearchBoxVisibilityFraction(0.5f);

        assertEquals(0.5f, mSearchBox.getAlpha(), 0.01f);
        assertEquals(0.5f, mSearchBox.getScaleY(), 0.01f);
        assertEquals(0.0f, mSearchBox.getTranslationY(), 0.01f);
    }

    @Test
    public void testManualSearchBoxAnimation_ToggleVisibility() {
        mPropertyModel.set(MANUAL_SEARCH_BOX_ANIMATION, true);

        mPropertyModel.set(SEARCH_BOX_VISIBLE, true);
        assertEquals(View.VISIBLE, mSearchBox.getVisibility());

        mPropertyModel.set(SEARCH_BOX_VISIBLE, false);
        assertEquals(View.GONE, mSearchBox.getVisibility());
    }

    @Test
    public void testSearchBoxTransitionOffset_movesSearchBoxWithPane() {
        layoutToolbar();
        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, -0.25f);

        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, -0.5f);

        assertEquals(-0.5f * TOOLBAR_WIDTH_PX, mSearchBox.getTranslationX(), 0.01f);
    }

    @Test
    public void testSearchBoxTransitionOffset_movesHairlineWithSearchBox() {
        layoutToolbar();

        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, -0.25f);

        assertEquals(-0.25f * TOOLBAR_WIDTH_PX, mHairline.getTranslationX(), 0.01f);
    }

    @Test
    public void testSearchBoxTransitionOffset_showsHiddenSearchBox() {
        layoutToolbar();

        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, 0.75f);

        assertEquals(View.VISIBLE, mSearchBox.getVisibility());
        assertEquals(0.75f * TOOLBAR_WIDTH_PX, mSearchBox.getTranslationX(), 0.01f);
    }

    @Test
    public void testSearchBoxTransitionIsIncognito_overridesPaneHint() {
        mPropertyModel.set(IS_INCOGNITO, false);

        mPropertyModel.set(SEARCH_BOX_TRANSITION_IS_INCOGNITO, true);

        assertEquals(
                mActivity.getString(R.string.hub_search_empty_hint_incognito),
                mSearchBoxText.getHint());
    }

    @Test
    public void testSearchBoxTransitionIsIncognito_winsOverPaneChange() {
        mPropertyModel.set(SEARCH_BOX_TRANSITION_IS_INCOGNITO, false);

        mPropertyModel.set(IS_INCOGNITO, true);

        assertEquals(mActivity.getString(R.string.hub_search_empty_hint), mSearchBoxText.getHint());
    }

    @Test
    public void testSearchBoxTransitionIsIncognito_cleared_restoresPaneHint() {
        mPropertyModel.set(IS_INCOGNITO, true);
        mPropertyModel.set(SEARCH_BOX_TRANSITION_IS_INCOGNITO, false);

        mPropertyModel.set(SEARCH_BOX_TRANSITION_IS_INCOGNITO, null);

        assertEquals(
                mActivity.getString(R.string.hub_search_empty_hint_incognito),
                mSearchBoxText.getHint());
    }

    @Test
    public void testSearchBoxTransition_defersVisibilityChange() {
        mPropertyModel.set(SEARCH_BOX_VISIBLE, true);
        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, -1.0f);

        mPropertyModel.set(SEARCH_BOX_VISIBLE, false);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(View.VISIBLE, mSearchBox.getVisibility());
        assertEquals(1.0f, mSearchBox.getScaleY(), 0.01f);
    }

    @Test
    public void testSearchBoxTransition_start_endsRunningHideAnimation() {
        mPropertyModel.set(SEARCH_BOX_VISIBLE, true);
        mPropertyModel.set(SEARCH_BOX_VISIBLE, false);

        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, 0.5f);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(View.VISIBLE, mSearchBox.getVisibility());
        assertEquals(1.0f, mSearchBox.getScaleY(), 0.01f);
    }

    @Test
    public void testSearchBoxTransition_defersVisibilityFraction() {
        mPropertyModel.set(MANUAL_SEARCH_BOX_ANIMATION, true);
        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, 0.5f);

        mPropertyModel.set(SEARCH_BOX_VISIBILITY_FRACTION, 0.3f);

        assertEquals(1.0f, mSearchBox.getScaleY(), 0.01f);
    }

    @Test
    public void testSearchBoxTransition_finish_appliesDeferredVisibility() {
        layoutToolbar();
        mPropertyModel.set(SEARCH_BOX_VISIBLE, true);
        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, -1.0f);
        mPropertyModel.set(SEARCH_BOX_VISIBLE, false);

        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, null);

        assertEquals(View.GONE, mSearchBox.getVisibility());
        assertEquals(0.0f, mSearchBox.getTranslationX(), 0.01f);
    }

    @Test
    public void testSearchBoxTransition_finish_keepsVisibleSearchBoxOpen() {
        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, -0.5f);
        mPropertyModel.set(SEARCH_BOX_VISIBLE, true);

        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, null);

        assertEquals(View.VISIBLE, mSearchBox.getVisibility());
        assertEquals(1.0f, mSearchBox.getScaleY(), 0.01f);
    }

    @Test
    public void testSearchBoxTransition_finish_resetsHairline() {
        layoutToolbar();
        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, -0.25f);

        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, null);

        assertEquals(0.0f, mHairline.getTranslationX(), 0.01f);
    }

    @Test
    public void testSearchBoxTransition_snapsCollapsedSearchBoxOpen() {
        mPropertyModel.set(MANUAL_SEARCH_BOX_ANIMATION, true);
        mPropertyModel.set(SEARCH_BOX_VISIBILITY_FRACTION, 0.3f);

        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, 0.0f);

        assertEquals(
                mActivity.getResources().getDimensionPixelSize(R.dimen.hub_search_box_height),
                mSearchBox.getLayoutParams().height);
        assertEquals(1.0f, mSearchBox.getScaleY(), 0.01f);
        assertEquals(1.0f, mSearchBox.getAlpha(), 0.01f);
    }

    @Test
    public void testSearchBoxTransition_start_keepsDisabledAlpha() {
        mPropertyModel.set(HUB_SEARCH_ENABLED_STATE, false);
        float disabledAlpha = mSearchBox.getAlpha();
        mPropertyModel.set(MANUAL_SEARCH_BOX_ANIMATION, true);
        mPropertyModel.set(SEARCH_BOX_VISIBILITY_FRACTION, 0.3f);

        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, 0.0f);

        assertNotEquals(1.0f, disabledAlpha, 0.01f);
        assertEquals(disabledAlpha, mSearchBox.getAlpha(), 0.01f);
    }

    @Test
    public void testSearchBoxTransition_finish_restoresCollapsedFraction() {
        mPropertyModel.set(MANUAL_SEARCH_BOX_ANIMATION, true);
        mPropertyModel.set(SEARCH_BOX_VISIBLE, true);
        mPropertyModel.set(SEARCH_BOX_VISIBILITY_FRACTION, 0.3f);
        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, 0.0f);

        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, null);

        assertEquals(0.3f, mSearchBox.getScaleY(), 0.01f);
    }

    @Test
    public void testSearchBoxTransition_finish_appliesDeferredFraction() {
        mPropertyModel.set(MANUAL_SEARCH_BOX_ANIMATION, true);
        mPropertyModel.set(SEARCH_BOX_VISIBLE, true);
        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, 0.5f);
        mPropertyModel.set(SEARCH_BOX_VISIBILITY_FRACTION, 0.3f);

        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, null);

        assertEquals(0.3f, mSearchBox.getScaleY(), 0.01f);
    }

    @Test
    public void testSearchBoxTransition_finish_keepsDisabledAlpha() {
        mPropertyModel.set(HUB_SEARCH_ENABLED_STATE, false);
        float disabledAlpha = mSearchBox.getAlpha();
        mPropertyModel.set(MANUAL_SEARCH_BOX_ANIMATION, true);
        mPropertyModel.set(SEARCH_BOX_VISIBLE, true);
        mPropertyModel.set(SEARCH_BOX_VISIBILITY_FRACTION, 1.0f);
        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, 0.5f);

        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, null);

        assertEquals(disabledAlpha, mSearchBox.getAlpha(), 0.01f);
    }

    @Test
    public void testSearchBoxTransition_finish_collapsesHiddenSearchBox() {
        // Pinned tabs collapsed and hid the search box, then ended their animation.
        mPropertyModel.set(MANUAL_SEARCH_BOX_ANIMATION, true);
        mPropertyModel.set(SEARCH_BOX_VISIBILITY_FRACTION, 0.2f);
        mPropertyModel.set(MANUAL_SEARCH_BOX_ANIMATION, false);
        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, 0.75f);

        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, null);

        assertEquals(0.2f, mSearchBox.getScaleY(), 0.01f);
        assertEquals(0.2f, mSearchBox.getAlpha(), 0.01f);
    }

    @Test
    public void testSearchBoxTransition_paintsSearchRowBehindOwningPaneOnly() {
        layoutToolbar();
        int searchRowTop =
                mToolbarContainer.findViewById(R.id.toolbar_action_container).getBottom();
        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, 0.75f);

        drawToolbarBackground();

        verify(mCanvas).clipRect(0, 0, TOOLBAR_WIDTH_PX, searchRowTop);
        verify(mCanvas)
                .clipRect(
                        0.75f * TOOLBAR_WIDTH_PX,
                        (float) searchRowTop,
                        1.75f * TOOLBAR_WIDTH_PX,
                        (float) TOOLBAR_HEIGHT_PX);
    }

    @Test
    public void testSearchBoxTransition_finish_paintsWholeBackground() {
        layoutToolbar();
        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, 0.75f);

        mPropertyModel.set(SEARCH_BOX_TRANSITION_OFFSET, null);
        drawToolbarBackground();

        verify(mCanvas, never()).clipRect(anyInt(), anyInt(), anyInt(), anyInt());
        verify(mCanvas, never()).clipRect(anyFloat(), anyFloat(), anyFloat(), anyFloat());
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    public void testSetPaneSwitcherButtonData_rebuildPreservesDefaultIndicatorColor() {
        FullButtonData buttonData = makeTestButtonData();
        FrameLayout container = inflateToolbarContainer();
        TabLayout paneSwitcher = container.findViewById(R.id.pane_switcher);
        PropertyModel model = new PropertyModel.Builder(HubToolbarProperties.ALL_KEYS).build();
        PropertyModelChangeProcessor.create(
                model, container.findViewById(R.id.hub_toolbar), HubToolbarViewBinder::bind);
        model.set(PANE_SWITCHER_BUTTON_DATA, Arrays.asList(buttonData, buttonData, buttonData));
        model.set(COLOR_MIXER, mColorMixer);
        RobolectricUtil.runAllBackgroundAndUi();

        model.set(PANE_SWITCHER_BUTTON_DATA, Arrays.asList(buttonData, buttonData));

        assertEquals(
                getExpectedSelectedTabIndicatorColor(HubColorScheme.DEFAULT),
                getSelectedTabIndicatorRenderedColor(paneSwitcher));
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    public void testSetPaneSwitcherButtonData_rebuildAfterSchemeChangePreservesIndicatorColor() {
        FullButtonData buttonData = makeTestButtonData();
        mPropertyModel.set(
                PANE_SWITCHER_BUTTON_DATA, Arrays.asList(buttonData, buttonData, buttonData));
        forceSetColorScheme(HubColorScheme.INCOGNITO);

        mPropertyModel.set(PANE_SWITCHER_BUTTON_DATA, Arrays.asList(buttonData, buttonData));

        assertEquals(
                getExpectedSelectedTabIndicatorColor(HubColorScheme.INCOGNITO),
                getSelectedTabIndicatorRenderedColor(mPaneSwitcher));
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    public void testSetPaneSwitcherButtonData_rebuildOnPaneAdditionPreservesIndicatorColor() {
        FullButtonData buttonData = makeTestButtonData();
        mPropertyModel.set(PANE_SWITCHER_BUTTON_DATA, Arrays.asList(buttonData, buttonData));
        forceSetColorScheme(HubColorScheme.INCOGNITO);

        mPropertyModel.set(
                PANE_SWITCHER_BUTTON_DATA, Arrays.asList(buttonData, buttonData, buttonData));

        assertEquals(
                getExpectedSelectedTabIndicatorColor(HubColorScheme.INCOGNITO),
                getSelectedTabIndicatorRenderedColor(mPaneSwitcher));
    }

    private FrameLayout inflateToolbarContainer() {
        int layoutId = mIsXrDevice ? R.layout.hub_xr_toolbar_layout : R.layout.hub_toolbar_layout;
        return (FrameLayout) LayoutInflater.from(mActivity).inflate(layoutId, null, false);
    }

    private @ColorInt int getExpectedSelectedTabIndicatorColor(@HubColorScheme int colorScheme) {
        if (HubUtils.isGtsUpdateEnabled()) {
            return HubColors.geTabItemSelectorColor(mActivity, colorScheme);
        }
        return HubColors.getSelectedIconColor(mActivity, colorScheme, false);
    }

    private @ColorInt int getSelectedTabIndicatorRenderedColor(TabLayout paneSwitcher) {
        Drawable indicator = paneSwitcher.getTabSelectedIndicator();
        Bitmap bitmap =
                Bitmap.createBitmap(
                        INDICATOR_BITMAP_SIZE_PX,
                        INDICATOR_BITMAP_SIZE_PX,
                        Bitmap.Config.ARGB_8888);
        indicator.setBounds(0, 0, INDICATOR_BITMAP_SIZE_PX, INDICATOR_BITMAP_SIZE_PX);
        indicator.draw(new Canvas(bitmap));
        int centerPx = INDICATOR_BITMAP_SIZE_PX / 2;
        return bitmap.getPixel(centerPx, centerPx);
    }

    private void drawToolbarBackground() {
        Drawable background = mToolbarContainer.findViewById(R.id.hub_toolbar).getBackground();
        background.setBounds(0, 0, TOOLBAR_WIDTH_PX, TOOLBAR_HEIGHT_PX);
        background.draw(mCanvas);
    }

    private void layoutToolbar() {
        mToolbarContainer.measure(
                MeasureSpec.makeMeasureSpec(TOOLBAR_WIDTH_PX, MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(TOOLBAR_HEIGHT_PX, MeasureSpec.EXACTLY));
        mToolbarContainer.layout(0, 0, TOOLBAR_WIDTH_PX, TOOLBAR_HEIGHT_PX);
    }

    /**
     * Setting the color twice forces {@link HubColorMixerImpl} to make a color scheme change
     * without an animation.
     */
    private void forceSetColorScheme(@HubColorScheme int colorScheme) {
        for (int i = 0; i < 2; i++) {
            mPane = mock();
            when(mPane.getColorScheme()).thenReturn(colorScheme);
            mFocusedPaneSupplier.set(mPane);
        }
    }
}
