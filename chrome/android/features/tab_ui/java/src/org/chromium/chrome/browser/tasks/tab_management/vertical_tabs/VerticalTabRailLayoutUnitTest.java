// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management.vertical_tabs;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.content.res.ColorStateList;
import android.content.res.Configuration;
import android.graphics.Outline;
import android.graphics.Rect;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.LayoutInflater;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.ImageView;
import android.widget.LinearLayout;

import androidx.constraintlayout.widget.ConstraintLayout;
import androidx.core.widget.ImageViewCompat;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.DeviceInfo;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.tasks.tab_management.TabListRecyclerView;
import org.chromium.chrome.browser.tasks.tab_management.TabUiThemeUtil;
import org.chromium.chrome.browser.tasks.tab_management.vertical_tabs.VerticalTabListProperties.RailCollapseState;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils;
import org.chromium.chrome.tab_ui.R;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for {@link VerticalTabRailLayout} and {@link VerticalTabListViewBinder}. */
@RunWith(BaseRobolectricTestRunner.class)
public class VerticalTabRailLayoutUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private VerticalTabRailLayout.RailEventListener mMockRailEventListener;
    @Mock private View.OnClickListener mSearchClickListener;
    @Mock private View.OnClickListener mNewTabClickListener;
    @Mock private View.OnClickListener mIncognitoClickListener;
    @Mock private View.OnClickListener mCollapseClickListener;
    @Mock private VerticalTabRailLayout.KeyEventListener mKeyEventListener;

    private Activity mActivity;
    private VerticalTabRailLayout mRailLayout;
    private PropertyModel mModel;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        Configuration config = mActivity.getResources().getConfiguration();
        config.smallestScreenWidthDp = 600;
        mActivity
                .getResources()
                .updateConfiguration(config, mActivity.getResources().getDisplayMetrics());
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(false);

        mRailLayout =
                (VerticalTabRailLayout)
                        LayoutInflater.from(mActivity)
                                .inflate(R.layout.vertical_tab_layout, null, false);
        mRailLayout.setRailEventListener(mMockRailEventListener);

        mModel =
                new PropertyModel.Builder(VerticalTabListProperties.ALL_KEYS)
                        .with(
                                VerticalTabListProperties.ON_SEARCH_CLICK_LISTENER,
                                mSearchClickListener)
                        .with(
                                VerticalTabListProperties.ON_NEW_TAB_CLICK_LISTENER,
                                mNewTabClickListener)
                        .with(
                                VerticalTabListProperties.ON_INCOGNITO_CLICK_LISTENER,
                                mIncognitoClickListener)
                        .with(VerticalTabListProperties.IS_INCOGNITO_BUTTON_VISIBLE, false)
                        .with(VerticalTabListProperties.IS_SEARCH_BUTTON_VISIBLE, true)
                        .with(
                                VerticalTabListProperties.ON_COLLAPSE_CLICK_LISTENER,
                                mCollapseClickListener)
                        .with(VerticalTabListProperties.IS_COLLAPSE_BUTTON_ENABLED, true)
                        .with(VerticalTabListProperties.COLLAPSE_STATE, RailCollapseState.EXPANDED)
                        .with(VerticalTabListProperties.IS_INCOGNITO, false)
                        .build();
    }

    @After
    public void tearDown() {
        DeviceInfo.resetIsDesktopForTesting();
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(null);
    }

    @Test
    public void testChildViewInflation() {
        assertNotNull(mRailLayout.getRecyclerView());
        assertNotNull(mRailLayout.getPinnedTabsRecyclerView());
        assertNotNull(mRailLayout.getPinnedTabsSeparatorView());
        assertNotNull(mRailLayout.getHeaderContainer());
        assertNotNull(mRailLayout.getFooterContainer());
        assertNotNull(mRailLayout.getIncognitoButton());
    }

    @Test
    public void testHeaderAndNewTabButtonTooltips() {
        View searchButton = mRailLayout.findViewById(R.id.tab_search_button);
        assertNotNull(searchButton);
        assertEquals(
                mRailLayout.getContext().getString(R.string.vertical_tabs_tab_search),
                searchButton.getTooltipText());

        View newTabButton = mRailLayout.findViewById(R.id.new_tab_button);
        assertNotNull(newTabButton);
        assertEquals(
                mRailLayout.getContext().getString(R.string.accessibility_toolbar_btn_new_tab),
                newTabButton.getTooltipText());

        View incognitoButton = mRailLayout.findViewById(R.id.new_incognito_tab_button);
        assertNotNull(incognitoButton);
        assertEquals(
                mRailLayout
                        .getContext()
                        .getString(R.string.accessibility_tabstrip_btn_incognito_toggle_standard),
                incognitoButton.getTooltipText());
    }

    @Test
    public void testSetCollapseState_ExpandedAndCollapsed() {
        LinearLayout header = mRailLayout.getHeaderContainer();
        View spacer = mRailLayout.findViewById(R.id.header_spacer);

        // 1. Expanded State (single row)
        mRailLayout.setCollapseState(RailCollapseState.EXPANDED);
        assertEquals(LinearLayout.HORIZONTAL, header.getOrientation());
        assertEquals(View.VISIBLE, spacer.getVisibility());

        // 2. Collapsed State (single column)
        mRailLayout.setCollapseState(RailCollapseState.COLLAPSED);
        assertEquals(LinearLayout.VERTICAL, header.getOrientation());
        assertEquals(View.GONE, spacer.getVisibility());

        View newTabButton = mRailLayout.findViewById(R.id.new_tab_button);
        boolean isTablet = VerticalTabUtils.isTablet(mActivity);
        assertEquals(
                mRailLayout.findViewById(R.id.collapse_button).getLayoutParams().width,
                newTabButton.getLayoutParams().width);
        if (isTablet) {
            assertEquals(
                    mActivity
                            .getResources()
                            .getDimensionPixelSize(
                                    R.dimen.vertical_tabs_footer_button_collapsed_height_tablet),
                    newTabButton.getLayoutParams().height);
        } else {
            assertEquals(
                    mRailLayout.findViewById(R.id.collapse_button).getLayoutParams().height,
                    newTabButton.getLayoutParams().height);
        }
        assertEquals(
                0.0f, ((LinearLayout.LayoutParams) newTabButton.getLayoutParams()).weight, 0.01f);
        assertEquals(
                Gravity.CENTER_HORIZONTAL,
                mRailLayout.getFooterContainer().getGravity() & Gravity.HORIZONTAL_GRAVITY_MASK);
    }

    @Test
    public void testSetCollapseState_SkipsUpdateWhenStateUnchanged() {
        int buttonWidth =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(
                                VerticalTabUtils.isTablet(mActivity)
                                        ? R.dimen.vertical_tabs_header_button_width_tablet
                                        : R.dimen.vertical_tabs_header_button_size);

        View searchButton = mRailLayout.findViewById(R.id.tab_search_button);

        // 1. Initial expanded state.
        mRailLayout.setCollapseState(RailCollapseState.EXPANDED);
        assertEquals(buttonWidth, searchButton.getLayoutParams().width);

        // 2. Mutate a layout param to a custom value to verify it is not overwritten.
        var params = searchButton.getLayoutParams();
        params.width = 999;
        searchButton.setLayoutParams(params);

        // 3. Set same state (EXPANDED).
        mRailLayout.setCollapseState(RailCollapseState.EXPANDED);
        // Action is skipped because collapse state hasn't changed; width remains custom value 999.
        assertEquals(999, searchButton.getLayoutParams().width);

        // 4. Change collapse state to COLLAPSED.
        mRailLayout.setCollapseState(RailCollapseState.COLLAPSED);
        // Action is performed; width is reset.
        assertEquals(buttonWidth, searchButton.getLayoutParams().width);
    }

    @Test
    public void testColdStart_DefaultExpanded_TransitionsToCollapsedOnStateChange() {
        LinearLayout header = mRailLayout.getHeaderContainer();

        // Initial cold start inflate defaults to expanded single row.
        assertEquals(LinearLayout.HORIZONTAL, header.getOrientation());

        // Set collapsed state transitions to vertical column.
        mRailLayout.setCollapseState(RailCollapseState.COLLAPSED);
        assertEquals(LinearLayout.VERTICAL, header.getOrientation());

        // Subsequent PropertyModel bind preserves the vertical layout params.
        VerticalTabListViewBinder.bind(mModel, mRailLayout, VerticalTabListProperties.IS_INCOGNITO);
        assertEquals(LinearLayout.VERTICAL, header.getOrientation());
    }

    @Test
    public void testExpandedForHovering_HeaderKeepsCollapsedPositions() {
        LinearLayout header = mRailLayout.getHeaderContainer();
        View collapseButton = mRailLayout.findViewById(R.id.collapse_button);
        View searchButton = mRailLayout.findViewById(R.id.tab_search_button);
        View headerSpacer = mRailLayout.findViewById(R.id.header_spacer);

        mRailLayout.setCollapseState(RailCollapseState.EXPANDED_FOR_HOVERING);

        // Header buttons stay stacked vertically, start-aligned at their collapsed centered offset.
        int collapsedRailWidth =
                ViewUtils.dpToPx(mActivity, VerticalTabUtils.SIDE_UI_CONTAINER_COLLAPSED_WIDTH_DP);
        int expectedButtonMarginStart =
                (collapsedRailWidth - mRailLayout.getHeaderButtonWidthPxForTesting()) / 2
                        - mRailLayout.getPaddingStart();
        assertEquals(LinearLayout.VERTICAL, header.getOrientation());
        assertEquals(Gravity.START, header.getGravity() & Gravity.RELATIVE_HORIZONTAL_GRAVITY_MASK);
        assertEquals(View.GONE, headerSpacer.getVisibility());
        assertEquals(
                expectedButtonMarginStart,
                ((ViewGroup.MarginLayoutParams) collapseButton.getLayoutParams()).getMarginStart());
        assertEquals(
                expectedButtonMarginStart,
                ((ViewGroup.MarginLayoutParams) searchButton.getLayoutParams()).getMarginStart());

        // The footer keeps the expanded layout, with the new tab button starting at the same offset
        // as the tab rows.
        View newTabButton = mRailLayout.getNewTabButton();
        assertEquals(LinearLayout.HORIZONTAL, mRailLayout.getFooterContainer().getOrientation());
        assertEquals(ViewGroup.LayoutParams.MATCH_PARENT, newTabButton.getLayoutParams().width);
        assertEquals(
                VerticalTabRailLayout.getCollapsedRailCenteringMarginStart(
                        mActivity, TabVerticalViewBinder.getCollapsedTabItemWidth(mActivity)),
                ((ViewGroup.MarginLayoutParams) newTabButton.getLayoutParams()).getMarginStart());

        // Collapsing keeps the exact same positions.
        mRailLayout.setCollapseState(RailCollapseState.COLLAPSED);
        assertEquals(Gravity.START, header.getGravity() & Gravity.RELATIVE_HORIZONTAL_GRAVITY_MASK);
        assertEquals(
                expectedButtonMarginStart,
                ((ViewGroup.MarginLayoutParams) collapseButton.getLayoutParams()).getMarginStart());
        assertEquals(
                expectedButtonMarginStart,
                ((ViewGroup.MarginLayoutParams) searchButton.getLayoutParams()).getMarginStart());
        // The collapsed footer centers the new tab button, so it has no explicit offset.
        assertEquals(
                0,
                ((ViewGroup.MarginLayoutParams) newTabButton.getLayoutParams()).getMarginStart());

        // Expanding resets the explicit offsets.
        mRailLayout.setCollapseState(RailCollapseState.EXPANDED);
        assertEquals(
                0,
                ((ViewGroup.MarginLayoutParams) collapseButton.getLayoutParams()).getMarginStart());
        assertEquals(
                0,
                ((ViewGroup.MarginLayoutParams) searchButton.getLayoutParams()).getMarginStart());
        assertEquals(
                0,
                ((ViewGroup.MarginLayoutParams) newTabButton.getLayoutParams()).getMarginStart());
    }

    @Test
    public void testExpandedForHovering_ClipsToRoundedRightCorners() {
        int radius =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.vertical_tabs_hover_overlay_corner_radius);
        mRailLayout.layout(0, 0, 200, 800);

        // The outline is shifted left by the radius, so only the right corners are rounded.
        Outline outline = new Outline();
        mRailLayout.getOutlineProvider().getOutline(mRailLayout, outline);
        Rect rect = new Rect();
        assertTrue(outline.getRect(rect));
        assertEquals(new Rect(-radius, 0, 200, 800), rect);
        assertEquals(radius, outline.getRadius(), 0f);

        // The clip turns on when expanded for hovering.
        mRailLayout.setCollapseState(RailCollapseState.EXPANDED_FOR_HOVERING);
        assertTrue(mRailLayout.getClipToOutline());

        // It stays on while the rail collapses back from hovering, so the corners shrink with the
        // width instead of snapping square.
        mRailLayout.setCollapseState(RailCollapseState.COLLAPSED);
        assertTrue(mRailLayout.getClipToOutline());

        mRailLayout.setCollapseState(RailCollapseState.EXPANDED_FOR_HOVERING);
        assertTrue(mRailLayout.getClipToOutline());

        // A manual expand turns it off, and a later manual collapse keeps it off.
        mRailLayout.setCollapseState(RailCollapseState.EXPANDED);
        assertFalse(mRailLayout.getClipToOutline());

        mRailLayout.setCollapseState(RailCollapseState.COLLAPSED);
        assertFalse(mRailLayout.getClipToOutline());
    }

    @Test
    public void testHoverOverlayCornerRadius_FollowsWidthPastCollapsedWidth() {
        int radius =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.vertical_tabs_hover_overlay_corner_radius);
        int collapsedWidth =
                ViewUtils.dpToPx(mActivity, VerticalTabUtils.SIDE_UI_CONTAINER_COLLAPSED_WIDTH_DP);

        // Square while the rail is at (or below) its collapsed width, i.e. when it still abuts the
        // web contents, e.g. at the start of the expand-on-hover animation.
        assertEquals(0, mRailLayout.getHoverOverlayCornerRadius(collapsedWidth - 1));
        assertEquals(0, mRailLayout.getHoverOverlayCornerRadius(collapsedWidth));
        // Grows with the width the rail extends over the web contents.
        assertEquals(1, mRailLayout.getHoverOverlayCornerRadius(collapsedWidth + 1));
        // Capped at the full radius.
        assertEquals(radius, mRailLayout.getHoverOverlayCornerRadius(collapsedWidth + radius));
        assertEquals(radius, mRailLayout.getHoverOverlayCornerRadius(collapsedWidth + radius * 4));

        // The outline uses the same radius.
        mRailLayout.layout(0, 0, collapsedWidth, 800);
        Outline outline = new Outline();
        mRailLayout.getOutlineProvider().getOutline(mRailLayout, outline);
        Rect rect = new Rect();
        assertTrue(outline.getRect(rect));
        assertEquals(new Rect(0, 0, collapsedWidth, 800), rect);
        assertEquals(0f, outline.getRadius(), 0f);
    }

    @Test
    public void testExpandedForHovering_SearchButtonSpansRailWithLabel() {
        View searchButton = mRailLayout.findViewById(R.id.tab_search_button);
        View searchIcon = mRailLayout.findViewById(R.id.tab_search_icon);
        View searchLabel = mRailLayout.findViewById(R.id.tab_search_label);
        int buttonWidth = mRailLayout.getHeaderButtonWidthPxForTesting();

        // Hovering: the button spans the rail and shows the label aligned with the tab titles.
        mRailLayout.setCollapseState(RailCollapseState.EXPANDED_FOR_HOVERING);
        assertEquals(ViewGroup.LayoutParams.MATCH_PARENT, searchButton.getLayoutParams().width);
        assertEquals(buttonWidth, searchIcon.getLayoutParams().width);
        assertEquals(View.VISIBLE, searchLabel.getVisibility());
        int searchLabelStart =
                ((ViewGroup.MarginLayoutParams) searchButton.getLayoutParams()).getMarginStart()
                        + buttonWidth
                        + ((ViewGroup.MarginLayoutParams) searchLabel.getLayoutParams())
                                .getMarginStart();
        assertEquals(VerticalTabRailLayout.getHoverTabTitleStart(mActivity), searchLabelStart);

        // Collapsed: icon-only button.
        mRailLayout.setCollapseState(RailCollapseState.COLLAPSED);
        assertEquals(buttonWidth, searchButton.getLayoutParams().width);
        assertEquals(buttonWidth, searchIcon.getLayoutParams().width);
        assertEquals(View.GONE, searchLabel.getVisibility());

        // Expanded: icon-only button.
        mRailLayout.setCollapseState(RailCollapseState.EXPANDED);
        assertEquals(buttonWidth, searchButton.getLayoutParams().width);
        assertEquals(buttonWidth, searchIcon.getLayoutParams().width);
        assertEquals(View.GONE, searchLabel.getVisibility());
    }

    @Test
    public void testExpandedForHovering_SeparatorKeepsCollapsedPosition() {
        ConstraintLayout.LayoutParams params =
                (ConstraintLayout.LayoutParams)
                        mRailLayout.getPinnedTabsSeparatorView().getLayoutParams();
        int separatorWidth =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.vertical_tabs_pinned_separator_width);
        int expectedMarginStart =
                VerticalTabRailLayout.getCollapsedRailCenteringMarginStart(
                        mActivity, separatorWidth);

        // Hovering: extends to the end of the tab rows from the collapsed start.
        mRailLayout.setCollapseState(RailCollapseState.EXPANDED_FOR_HOVERING);
        assertEquals(ConstraintLayout.LayoutParams.MATCH_CONSTRAINT, params.width);
        assertEquals(expectedMarginStart, params.getMarginStart());
        assertEquals(0f, params.horizontalBias, 0f);

        // Collapsed: same position as hovering.
        mRailLayout.setCollapseState(RailCollapseState.COLLAPSED);
        assertEquals(separatorWidth, params.width);
        assertEquals(expectedMarginStart, params.getMarginStart());
        assertEquals(0f, params.horizontalBias, 0f);

        // Expanded: fixed width, centered.
        mRailLayout.setCollapseState(RailCollapseState.EXPANDED);
        assertEquals(separatorWidth, params.width);
        assertEquals(0, params.getMarginStart());
        assertEquals(0.5f, params.horizontalBias, 0f);
    }

    @Test
    public void testSetDesktopWindowSpacerVisible() {
        View spacer = mRailLayout.findViewById(R.id.desktop_window_spacer);
        mRailLayout.setDesktopWindowSpacerVisibleForTesting(true);
        assertEquals(View.VISIBLE, spacer.getVisibility());

        mRailLayout.setDesktopWindowSpacerVisibleForTesting(false);
        assertEquals(View.GONE, spacer.getVisibility());
    }

    @Test
    public void testSetDesktopWindowSpacerHeight() {
        View spacer = mRailLayout.findViewById(R.id.desktop_window_spacer);

        mRailLayout.setDesktopWindowSpacerHeight(48);
        assertEquals(View.VISIBLE, spacer.getVisibility());
        assertEquals(48, spacer.getLayoutParams().height);

        // Fullscreen / split-screen with status bar + caption bar height.
        mRailLayout.setDesktopWindowSpacerHeight(72);
        assertEquals(View.VISIBLE, spacer.getVisibility());
        assertEquals(72, spacer.getLayoutParams().height);

        mRailLayout.setDesktopWindowSpacerHeight(0);
        assertEquals(View.GONE, spacer.getVisibility());
    }

    @Test
    public void testDispatchEvents_ForwardedToRailEventListener() {
        measureAndLayout(mRailLayout, 200, 500);

        MotionEvent hoverEvent = obtainMouseEvent(MotionEvent.ACTION_HOVER_MOVE);
        mRailLayout.dispatchGenericMotionEvent(hoverEvent);
        verify(mMockRailEventListener).onGenericMotionEventDispatched(hoverEvent);
        hoverEvent.recycle();

        MotionEvent touchEvent = obtainMouseEvent(MotionEvent.ACTION_UP);
        mRailLayout.dispatchTouchEvent(touchEvent);
        verify(mMockRailEventListener).onTouchEventDispatched(touchEvent);
        touchEvent.recycle();
    }

    @Test
    public void testDispatchEvents_NotForwardedWithoutListener() {
        mRailLayout.setRailEventListener(null);
        measureAndLayout(mRailLayout, 200, 500);

        MotionEvent hoverEvent = obtainMouseEvent(MotionEvent.ACTION_HOVER_MOVE);
        mRailLayout.dispatchGenericMotionEvent(hoverEvent);
        hoverEvent.recycle();
        MotionEvent touchEvent = obtainMouseEvent(MotionEvent.ACTION_UP);
        mRailLayout.dispatchTouchEvent(touchEvent);
        touchEvent.recycle();

        verifyNoInteractions(mMockRailEventListener);
    }

    @Test
    public void testDispatchGenericMotionEvent_consumesMouseEvents() {
        mRailLayout.setCollapseState(RailCollapseState.COLLAPSED);
        measureAndLayout(mRailLayout, 200, 500);

        MotionEvent pressEvent =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_BUTTON_PRESS, 50f, 50f, 0);
        pressEvent.setSource(InputDevice.SOURCE_MOUSE);
        assertTrue(mRailLayout.dispatchGenericMotionEvent(pressEvent));

        MotionEvent releaseEvent =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_BUTTON_RELEASE, 50f, 50f, 0);
        releaseEvent.setSource(InputDevice.SOURCE_MOUSE);
        assertTrue(mRailLayout.dispatchGenericMotionEvent(releaseEvent));

        MotionEvent scrollEvent = MotionEvent.obtain(0, 0, MotionEvent.ACTION_SCROLL, 50f, 50f, 0);
        scrollEvent.setSource(InputDevice.SOURCE_MOUSE);
        assertTrue(mRailLayout.dispatchGenericMotionEvent(scrollEvent));

        MotionEvent stylusScrollEvent =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_SCROLL, 50f, 50f, 0);
        stylusScrollEvent.setSource(InputDevice.SOURCE_STYLUS);
        assertTrue(mRailLayout.dispatchGenericMotionEvent(stylusScrollEvent));

        MotionEvent joystickScrollEvent =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_SCROLL, 50f, 50f, 0);
        joystickScrollEvent.setSource(InputDevice.SOURCE_JOYSTICK);
        assertFalse(mRailLayout.dispatchGenericMotionEvent(joystickScrollEvent));

        MotionEvent otherEvent = MotionEvent.obtain(0, 0, MotionEvent.ACTION_MOVE, 50f, 50f, 0);
        otherEvent.setSource(InputDevice.SOURCE_MOUSE);
        assertFalse(mRailLayout.dispatchGenericMotionEvent(otherEvent));
    }

    private static MotionEvent obtainMouseEvent(int action) {
        MotionEvent event = MotionEvent.obtain(0, 0, action, 100f, 250f, 0);
        event.setSource(InputDevice.SOURCE_MOUSE);
        return event;
    }

    @Test
    public void testBindSearchButtonVisibility() {
        View searchButton = mRailLayout.findViewById(R.id.tab_search_button);
        assertNotNull(searchButton);

        mModel.set(VerticalTabListProperties.IS_SEARCH_BUTTON_VISIBLE, false);
        VerticalTabListViewBinder.bind(
                mModel, mRailLayout, VerticalTabListProperties.IS_SEARCH_BUTTON_VISIBLE);
        assertEquals(View.GONE, searchButton.getVisibility());

        mModel.set(VerticalTabListProperties.IS_SEARCH_BUTTON_VISIBLE, true);
        VerticalTabListViewBinder.bind(
                mModel, mRailLayout, VerticalTabListProperties.IS_SEARCH_BUTTON_VISIBLE);
        assertEquals(View.VISIBLE, searchButton.getVisibility());
    }

    @Test
    public void testBindClickListeners() {
        VerticalTabListViewBinder.bind(
                mModel, mRailLayout, VerticalTabListProperties.ON_SEARCH_CLICK_LISTENER);
        View searchButton = mRailLayout.findViewById(R.id.tab_search_button);
        searchButton.performClick();
        verify(mSearchClickListener).onClick(searchButton);

        VerticalTabListViewBinder.bind(
                mModel, mRailLayout, VerticalTabListProperties.ON_NEW_TAB_CLICK_LISTENER);
        View newTabButton = mRailLayout.findViewById(R.id.new_tab_button);
        newTabButton.performClick();
        verify(mNewTabClickListener).onClick(newTabButton);

        VerticalTabListViewBinder.bind(
                mModel, mRailLayout, VerticalTabListProperties.ON_INCOGNITO_CLICK_LISTENER);
        View incognitoButton = mRailLayout.findViewById(R.id.new_incognito_tab_button);
        incognitoButton.performClick();
        verify(mIncognitoClickListener).onClick(incognitoButton);

        VerticalTabListViewBinder.bind(
                mModel, mRailLayout, VerticalTabListProperties.ON_COLLAPSE_CLICK_LISTENER);
        View collapseButton = mRailLayout.findViewById(R.id.collapse_button);
        collapseButton.performClick();
        verify(mCollapseClickListener).onClick(collapseButton);
    }

    @Test
    public void testBindCollapseButtonEnabled() {
        View collapseButton = mRailLayout.findViewById(R.id.collapse_button);

        mModel.set(VerticalTabListProperties.IS_COLLAPSE_BUTTON_ENABLED, false);
        VerticalTabListViewBinder.bind(
                mModel, mRailLayout, VerticalTabListProperties.IS_COLLAPSE_BUTTON_ENABLED);
        assertFalse(collapseButton.isEnabled());
        assertEquals(0.38f, collapseButton.getAlpha(), 0.01f);

        mModel.set(VerticalTabListProperties.IS_COLLAPSE_BUTTON_ENABLED, true);
        VerticalTabListViewBinder.bind(
                mModel, mRailLayout, VerticalTabListProperties.IS_COLLAPSE_BUTTON_ENABLED);
        assertTrue(collapseButton.isEnabled());
        assertEquals(1.0f, collapseButton.getAlpha(), 0.01f);
    }

    @Test
    public void testBindCollapseState() {
        mModel.set(VerticalTabListProperties.COLLAPSE_STATE, RailCollapseState.COLLAPSED);
        VerticalTabListViewBinder.bind(
                mModel, mRailLayout, VerticalTabListProperties.COLLAPSE_STATE);
        assertEquals(View.GONE, mRailLayout.findViewById(R.id.header_spacer).getVisibility());

        mModel.set(VerticalTabListProperties.COLLAPSE_STATE, RailCollapseState.EXPANDED);
        VerticalTabListViewBinder.bind(
                mModel, mRailLayout, VerticalTabListProperties.COLLAPSE_STATE);
        assertEquals(View.VISIBLE, mRailLayout.findViewById(R.id.header_spacer).getVisibility());
    }

    @Test
    public void testSearchButtonBackground() {
        View searchButton = mRailLayout.findViewById(R.id.tab_search_button);
        assertEquals(
                R.drawable.vertical_tabs_button_background,
                shadowOf(searchButton.getBackground()).getCreatedFromResId());
    }

    @Test
    public void testBindIncognitoColors_Regular() {
        mModel.set(VerticalTabListProperties.IS_INCOGNITO, false);
        VerticalTabListViewBinder.bind(mModel, mRailLayout, VerticalTabListProperties.IS_INCOGNITO);

        ColorDrawable bg = (ColorDrawable) mRailLayout.getBackground();
        assertNotNull(bg);
        assertEquals(
                TabUiThemeUtil.getTabStripBackgroundColor(mActivity, /* isIncognito= */ false),
                bg.getColor());

        ImageView collapseButton = mRailLayout.findViewById(R.id.collapse_button);
        ColorStateList iconTint = ImageViewCompat.getImageTintList(collapseButton);
        assertNotNull(iconTint);
        assertEquals(SemanticColorUtils.getDefaultIconColor(mActivity), iconTint.getDefaultColor());

        View searchButton = mRailLayout.findViewById(R.id.tab_search_button);
        assertNull(searchButton.getBackgroundTintList());

        View incognitoButton = mRailLayout.findViewById(R.id.new_incognito_tab_button);
        assertEquals(
                mActivity.getString(R.string.accessibility_tabstrip_btn_incognito_toggle_standard),
                incognitoButton.getContentDescription());
        assertEquals(
                mActivity.getString(R.string.accessibility_tabstrip_btn_incognito_toggle_standard),
                incognitoButton.getTooltipText());
    }

    @Test
    public void testBindIncognitoColors_Incognito() {
        mModel.set(VerticalTabListProperties.IS_INCOGNITO, true);
        VerticalTabListViewBinder.bind(mModel, mRailLayout, VerticalTabListProperties.IS_INCOGNITO);

        ColorDrawable bg = (ColorDrawable) mRailLayout.getBackground();
        assertNotNull(bg);
        assertEquals(
                TabUiThemeUtil.getTabStripBackgroundColor(mActivity, /* isIncognito= */ true),
                bg.getColor());

        ImageView collapseButton = mRailLayout.findViewById(R.id.collapse_button);
        ColorStateList iconTint = ImageViewCompat.getImageTintList(collapseButton);
        assertNotNull(iconTint);
        assertEquals(
                mActivity.getColor(R.color.incognito_tab_action_button_color),
                iconTint.getDefaultColor());

        View searchButton = mRailLayout.findViewById(R.id.tab_search_button);
        ColorStateList buttonBgTint = searchButton.getBackgroundTintList();
        assertNotNull(buttonBgTint);
        assertEquals(
                mActivity.getColor(R.color.incognito_vertical_tabs_button_background_color),
                buttonBgTint.getDefaultColor());

        View incognitoButton = mRailLayout.findViewById(R.id.new_incognito_tab_button);
        assertEquals(
                mActivity.getString(R.string.accessibility_tabstrip_btn_incognito_toggle_incognito),
                incognitoButton.getContentDescription());
        assertEquals(
                mActivity.getString(R.string.accessibility_tabstrip_btn_incognito_toggle_incognito),
                incognitoButton.getTooltipText());
    }

    @Test
    public void testBindIncognitoColors_WhenShouldOpenIncognitoAsWindow() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);

        mRailLayout.setBackground(null);
        mModel.set(VerticalTabListProperties.IS_INCOGNITO, true);
        VerticalTabListViewBinder.bind(mModel, mRailLayout, VerticalTabListProperties.IS_INCOGNITO);

        // When shouldOpenIncognitoAsWindow is true, updateIncognitoColors returns early without
        // overriding background or tints.
        assertNull(mRailLayout.getBackground());

        View incognitoButton = mRailLayout.findViewById(R.id.new_incognito_tab_button);
        assertEquals(
                mActivity.getString(R.string.accessibility_tabstrip_btn_incognito_toggle_incognito),
                incognitoButton.getContentDescription());
        assertEquals(
                mActivity.getString(R.string.accessibility_tabstrip_btn_incognito_toggle_incognito),
                incognitoButton.getTooltipText());
    }

    @Test
    public void testButtonDimensions_TabletVsNonTablet() {
        // Touch tablet device (default in setUp, uncollapsed)
        int expectedTouchButtonWidth =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.vertical_tabs_header_button_width_tablet);
        int expectedTouchButtonHeight =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.vertical_tabs_header_button_height_tablet);
        int expectedTouchNewTabHeight =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.vertical_tabs_footer_button_height_tablet);

        assertEquals(44, expectedTouchButtonWidth);
        assertEquals(36, expectedTouchButtonHeight);
        assertEquals(40, expectedTouchNewTabHeight);

        View collapseButton = mRailLayout.findViewById(R.id.collapse_button);
        View searchButton = mRailLayout.findViewById(R.id.tab_search_button);
        assertEquals(expectedTouchButtonWidth, collapseButton.getLayoutParams().width);
        assertEquals(expectedTouchButtonHeight, collapseButton.getLayoutParams().height);
        assertEquals(expectedTouchButtonWidth, searchButton.getLayoutParams().width);
        assertEquals(expectedTouchButtonHeight, searchButton.getLayoutParams().height);

        View newTabButton = mRailLayout.findViewById(R.id.new_tab_button);
        assertEquals(expectedTouchNewTabHeight, newTabButton.getLayoutParams().height);
        View incognitoButton = mRailLayout.findViewById(R.id.new_incognito_tab_button);

        // Collapsed state on tablet
        mRailLayout.setCollapseState(RailCollapseState.COLLAPSED);
        int expectedCollapsedFooterWidth =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(
                                R.dimen.vertical_tabs_footer_button_collapsed_width_tablet);
        int expectedCollapsedFooterHeight =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(
                                R.dimen.vertical_tabs_footer_button_collapsed_height_tablet);

        assertEquals(44, expectedCollapsedFooterWidth);
        assertEquals(40, expectedCollapsedFooterHeight);

        // The stacked header buttons are spaced to a 44dp pitch.
        int expectedHeaderButtonGap =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.vertical_tabs_header_button_gap_tablet);
        assertEquals(8, expectedHeaderButtonGap);
        assertEquals(
                expectedHeaderButtonGap,
                ((ViewGroup.MarginLayoutParams) collapseButton.getLayoutParams()).bottomMargin);
        mRailLayout.setCollapseState(RailCollapseState.EXPANDED);
        assertEquals(
                0, ((ViewGroup.MarginLayoutParams) collapseButton.getLayoutParams()).bottomMargin);
        mRailLayout.setCollapseState(RailCollapseState.COLLAPSED);

        assertEquals(expectedTouchButtonWidth, collapseButton.getLayoutParams().width);
        assertEquals(expectedTouchButtonHeight, collapseButton.getLayoutParams().height);
        assertEquals(expectedTouchButtonWidth, searchButton.getLayoutParams().width);
        assertEquals(expectedTouchButtonHeight, searchButton.getLayoutParams().height);
        assertEquals(expectedCollapsedFooterWidth, newTabButton.getLayoutParams().width);
        assertEquals(expectedCollapsedFooterHeight, newTabButton.getLayoutParams().height);

        // Non-tablet device (loads values)
        Configuration nonTabletConfig =
                new Configuration(mActivity.getResources().getConfiguration());
        nonTabletConfig.smallestScreenWidthDp = 320;
        android.content.Context nonTabletContext =
                mActivity.createConfigurationContext(nonTabletConfig);

        int expectedDefaultButtonSize =
                nonTabletContext
                        .getResources()
                        .getDimensionPixelSize(R.dimen.vertical_tabs_header_button_size);
        int expectedDefaultNewTabHeight =
                nonTabletContext
                        .getResources()
                        .getDimensionPixelSize(R.dimen.vertical_tabs_footer_button_height);

        assertEquals(32, expectedDefaultButtonSize);
        assertEquals(32, expectedDefaultNewTabHeight);
    }

    @Test
    public void testBindIncognitoButtonVisibilityAndLayout() {
        View incognitoButton = mRailLayout.findViewById(R.id.new_incognito_tab_button);
        View newTabButton = mRailLayout.findViewById(R.id.new_tab_button);
        LinearLayout footerContainer = mRailLayout.findViewById(R.id.vertical_tab_footer_container);
        assertNotNull(incognitoButton);
        assertNotNull(newTabButton);
        assertNotNull(footerContainer);

        // Initially gone
        assertEquals(View.GONE, incognitoButton.getVisibility());

        // Set visible
        mModel.set(VerticalTabListProperties.IS_INCOGNITO_BUTTON_VISIBLE, true);
        VerticalTabListViewBinder.bind(
                mModel, mRailLayout, VerticalTabListProperties.IS_INCOGNITO_BUTTON_VISIBLE);
        assertEquals(View.VISIBLE, incognitoButton.getVisibility());

        // In expanded state with incognito button visible
        mRailLayout.setCollapseState(RailCollapseState.EXPANDED);
        assertEquals(LinearLayout.HORIZONTAL, footerContainer.getOrientation());
        LinearLayout.LayoutParams newTabParams =
                (LinearLayout.LayoutParams) newTabButton.getLayoutParams();
        LinearLayout.LayoutParams incognitoParams =
                (LinearLayout.LayoutParams) incognitoButton.getLayoutParams();
        assertEquals(1.0f, newTabParams.weight, 0.01f);
        assertEquals(0, newTabParams.width);
        int expectedChipSize =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(
                                VerticalTabUtils.isTablet(mActivity)
                                        ? R.dimen.vertical_tabs_footer_button_height_tablet
                                        : R.dimen.vertical_tabs_footer_button_height);
        assertEquals(expectedChipSize, incognitoParams.width);
        assertEquals(expectedChipSize, incognitoParams.height);

        // In collapsed state
        mRailLayout.setCollapseState(RailCollapseState.COLLAPSED);
        assertEquals(LinearLayout.VERTICAL, footerContainer.getOrientation());
        LinearLayout.LayoutParams collapsedNewTabParams =
                (LinearLayout.LayoutParams) newTabButton.getLayoutParams();
        LinearLayout.LayoutParams collapsedIncognitoParams =
                (LinearLayout.LayoutParams) incognitoButton.getLayoutParams();
        boolean isTablet = VerticalTabUtils.isTablet(mActivity);
        int expectedCollapsedWidth =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(
                                isTablet
                                        ? R.dimen.vertical_tabs_footer_button_collapsed_width_tablet
                                        : R.dimen.vertical_tabs_header_button_size);
        int expectedCollapsedHeight =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(
                                isTablet
                                        ? R.dimen
                                                .vertical_tabs_footer_button_collapsed_height_tablet
                                        : R.dimen.vertical_tabs_header_button_size);
        assertEquals(expectedCollapsedWidth, collapsedNewTabParams.width);
        assertEquals(expectedCollapsedHeight, collapsedNewTabParams.height);
        assertEquals(expectedCollapsedWidth, collapsedIncognitoParams.width);
        assertEquals(expectedCollapsedHeight, collapsedIncognitoParams.height);

        // Set gone again
        mModel.set(VerticalTabListProperties.IS_INCOGNITO_BUTTON_VISIBLE, false);
        VerticalTabListViewBinder.bind(
                mModel, mRailLayout, VerticalTabListProperties.IS_INCOGNITO_BUTTON_VISIBLE);
        assertEquals(View.GONE, incognitoButton.getVisibility());
    }

    @Test
    public void testButtonDimensions_TabletVsDesktop() {
        DeviceInfo.setIsDesktopForTesting(false);
        VerticalTabRailLayout tabletLayout =
                (VerticalTabRailLayout)
                        LayoutInflater.from(mActivity)
                                .inflate(R.layout.vertical_tab_layout, null, false);
        assertEquals(
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.vertical_tabs_header_button_width_tablet),
                tabletLayout.getHeaderButtonWidthPxForTesting());
        assertEquals(
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.vertical_tabs_header_button_height_tablet),
                tabletLayout.getHeaderButtonHeightPxForTesting());
        assertEquals(
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.vertical_tabs_footer_button_height_tablet),
                tabletLayout.getIncognitoChipSizePxForTesting());

        ImageView tabletCollapseButton = tabletLayout.findViewById(R.id.collapse_button);
        ImageView tabletSearchButton = tabletLayout.findViewById(R.id.tab_search_icon);
        Drawable initialTabletSearchDrawable = tabletSearchButton.getDrawable();
        assertEquals(
                R.drawable.vertical_tabs_menu_collapse_24dp,
                shadowOf(tabletCollapseButton.getDrawable()).getCreatedFromResId());
        assertEquals(
                R.drawable.ic_manage_search_24dp,
                shadowOf(initialTabletSearchDrawable).getCreatedFromResId());
        tabletLayout.setCollapseState(RailCollapseState.COLLAPSED);
        Drawable collapsedTabletDrawable = tabletCollapseButton.getDrawable();
        assertEquals(
                R.drawable.vertical_tabs_menu_expand_24dp,
                shadowOf(collapsedTabletDrawable).getCreatedFromResId());
        assertSame(initialTabletSearchDrawable, tabletSearchButton.getDrawable());
        tabletLayout.setCollapseState(RailCollapseState.EXPANDED_FOR_HOVERING);
        assertSame(collapsedTabletDrawable, tabletCollapseButton.getDrawable());
        assertSame(initialTabletSearchDrawable, tabletSearchButton.getDrawable());
        tabletLayout.setCollapseState(RailCollapseState.COLLAPSED);
        assertSame(collapsedTabletDrawable, tabletCollapseButton.getDrawable());
        tabletLayout.setCollapseState(RailCollapseState.EXPANDED);
        assertEquals(
                R.drawable.vertical_tabs_menu_collapse_24dp,
                shadowOf(tabletCollapseButton.getDrawable()).getCreatedFromResId());
        assertSame(initialTabletSearchDrawable, tabletSearchButton.getDrawable());

        DeviceInfo.setIsDesktopForTesting(true);
        VerticalTabRailLayout desktopLayout =
                (VerticalTabRailLayout)
                        LayoutInflater.from(mActivity)
                                .inflate(R.layout.vertical_tab_layout, null, false);
        assertEquals(
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.vertical_tabs_header_button_size),
                desktopLayout.getHeaderButtonWidthPxForTesting());
        assertEquals(
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.vertical_tabs_header_button_size),
                desktopLayout.getHeaderButtonHeightPxForTesting());
        assertEquals(
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.vertical_tabs_footer_button_height),
                desktopLayout.getIncognitoChipSizePxForTesting());
        ImageView desktopCollapseButton = desktopLayout.findViewById(R.id.collapse_button);
        ImageView desktopSearchButton = desktopLayout.findViewById(R.id.tab_search_icon);
        assertEquals(
                R.drawable.vertical_tabs_menu_collapse,
                shadowOf(desktopCollapseButton.getDrawable()).getCreatedFromResId());
        assertEquals(
                R.drawable.ic_manage_search_20dp,
                shadowOf(desktopSearchButton.getDrawable()).getCreatedFromResId());
        desktopLayout.setCollapseState(RailCollapseState.COLLAPSED);
        assertEquals(
                0,
                ((ViewGroup.MarginLayoutParams) desktopCollapseButton.getLayoutParams())
                        .bottomMargin);
        assertEquals(
                R.drawable.vertical_tabs_menu_expand,
                shadowOf(desktopCollapseButton.getDrawable()).getCreatedFromResId());
    }

    @Test
    public void testPinnedTabsRecyclerViewPadding() {
        int expectedPaddingTop =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.vertical_tab_pinned_tabs_padding_top);
        int expectedPaddingBottom =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.vertical_tab_pinned_tabs_padding_bottom);
        assertEquals(expectedPaddingTop, mRailLayout.getPinnedTabsRecyclerView().getPaddingTop());
        assertEquals(
                expectedPaddingBottom, mRailLayout.getPinnedTabsRecyclerView().getPaddingBottom());
    }

    @Test
    public void testDispatchKeyEvent_DelegatesToKeyEventListener() {
        mRailLayout.setKeyEventListener(mKeyEventListener);

        KeyEvent event =
                new KeyEvent(
                        0,
                        0,
                        KeyEvent.ACTION_DOWN,
                        KeyEvent.KEYCODE_DPAD_UP,
                        0,
                        KeyEvent.META_CTRL_ON);

        when(mKeyEventListener.onKeyEvent(event)).thenReturn(true);
        assertTrue(mRailLayout.dispatchKeyEvent(event));
        verify(mKeyEventListener).onKeyEvent(event);

        when(mKeyEventListener.onKeyEvent(event)).thenReturn(false);
        assertFalse(mRailLayout.dispatchKeyEvent(event));
    }

    @Test
    public void testOnMeasure_CapsPinnedTabsRecyclerViewToFiftyPercent() {
        mRailLayout.getPinnedTabsRecyclerView().setVisibility(View.VISIBLE);

        int parentWidth = 300;
        int parentHeight = 1000;

        // 1. Calls our overridden #onMeasure. Initial pass measures static child views (header,
        // footer, spacer), so getMeasuredHeight could be 0.
        measureAndLayout(mRailLayout, parentWidth, parentHeight);

        // 2. Clear the measurement cache so that our overridden #onMeasure runs again with measured
        // children, simulating the second onMeasure pass.
        mRailLayout.forceLayout();
        measureAndLayout(mRailLayout, parentWidth, parentHeight);

        // Header, footer, and spacer heights are determined during layout
        int headerHeight = mRailLayout.getHeaderContainer().getMeasuredHeight();
        int footerHeight = mRailLayout.getFooterContainer().getMeasuredHeight();
        int spacerHeight =
                mRailLayout.findViewById(R.id.desktop_window_spacer).getVisibility() == View.VISIBLE
                        ? mRailLayout.findViewById(R.id.desktop_window_spacer).getMeasuredHeight()
                        : 0;

        int expectedAvailableSpace = parentHeight - headerHeight - footerHeight - spacerHeight;
        int expectedMaxPinnedHeight = expectedAvailableSpace / 2;

        ViewGroup.LayoutParams lp = mRailLayout.getPinnedTabsRecyclerView().getLayoutParams();
        assertTrue(lp instanceof ConstraintLayout.LayoutParams);
        ConstraintLayout.LayoutParams clp = (ConstraintLayout.LayoutParams) lp;

        // Verify that clp.matchConstraintMaxHeight was set to exactly 50% of available space.
        assertEquals(expectedMaxPinnedHeight, clp.matchConstraintMaxHeight);
        assertTrue(clp.constrainedHeight);
    }

    @Test
    public void testOnMeasure_PinnedTabsRecyclerViewGone_DoesNotEnforceMaxHeight() {
        // Simulate having no pinned tabs.
        mRailLayout.getPinnedTabsRecyclerView().setVisibility(View.GONE);

        ConstraintLayout.LayoutParams clp =
                (ConstraintLayout.LayoutParams)
                        mRailLayout.getPinnedTabsRecyclerView().getLayoutParams();

        // Hard-code it to a sentinel value.
        clp.matchConstraintMaxHeight = -1;

        // Trigger our overridden #onMeasure.
        measureAndLayout(mRailLayout, 300, 1000);
        assertEquals(
                "#onMeasure should not have updated the layout params.",
                -1,
                clp.matchConstraintMaxHeight);
    }

    @Test
    public void testPinnedTabsRecyclerView_XmlAttributes() {
        TabListRecyclerView pinnedRv = mRailLayout.getPinnedTabsRecyclerView();
        assertNotNull(pinnedRv);
        // Verify android:scrollbars="vertical" is enabled in XML.
        assertTrue(pinnedRv.isVerticalScrollBarEnabled());

        // Obtain constrainedHeight which is a unique layout param to ConstraintLayout.
        ViewGroup.LayoutParams lp = pinnedRv.getLayoutParams();
        assertTrue(lp instanceof ConstraintLayout.LayoutParams);
        ConstraintLayout.LayoutParams clp = (ConstraintLayout.LayoutParams) lp;

        // Verify app:layout_constrainedHeight="true"
        assertTrue("layout_constrainedHeight must be true", clp.constrainedHeight);
    }

    @Test
    public void testPinnedTabsSeparatorViewInflation() {
        View separator = mRailLayout.getPinnedTabsSeparatorView();
        assertNotNull(separator);
        assertEquals(View.GONE, separator.getVisibility());

        // Verify XML attributes (width, height, background drawable).
        int expectedWidth =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.vertical_tabs_pinned_separator_width);
        int expectedHeight =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.vertical_tabs_pinned_separator_height);
        ViewGroup.LayoutParams lp = separator.getLayoutParams();
        assertEquals(expectedWidth, lp.width);
        assertEquals(expectedHeight, lp.height);
        assertNotNull(separator.getBackground());
    }

    @Test
    public void testSetPinnedTabsSeparatorVisible_True() {
        View separator = mRailLayout.getPinnedTabsSeparatorView();
        assertNotNull(separator);

        mRailLayout.setPinnedTabsSeparatorVisible(true);

        assertEquals(View.VISIBLE, separator.getVisibility());

        // Verify top margin was dynamically applied to regular tabs RecyclerView.
        int expectedMargin =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(
                                R.dimen.vertical_tabs_pinned_separator_margin_vertical);
        ViewGroup.MarginLayoutParams lp =
                (ViewGroup.MarginLayoutParams) mRailLayout.getRecyclerView().getLayoutParams();
        assertEquals(expectedMargin, lp.topMargin);
    }

    @Test
    public void testSetPinnedTabsSeparatorVisible_False() {
        View separator = mRailLayout.getPinnedTabsSeparatorView();
        assertNotNull(separator);

        // Turn on first so margin is non-zero.
        mRailLayout.setPinnedTabsSeparatorVisible(true);
        assertEquals(View.VISIBLE, separator.getVisibility());

        // Toggle back off.
        mRailLayout.setPinnedTabsSeparatorVisible(false);

        assertEquals(View.GONE, separator.getVisibility());

        // Verify top margin is reset back to 0.
        ViewGroup.MarginLayoutParams lp =
                (ViewGroup.MarginLayoutParams) mRailLayout.getRecyclerView().getLayoutParams();
        assertEquals(0, lp.topMargin);
    }

    @Test
    public void testDispatchTouchEvent_InvokesOnTouchDownListenerOnlyOnActionDown() {
        Runnable onTouchDownListener = mock(Runnable.class);
        mRailLayout.setOnTouchDownListener(onTouchDownListener);

        MotionEvent downEvent =
                MotionEvent.obtain(
                        /* downTime= */ 100L,
                        /* eventTime= */ 100L,
                        /* action= */ MotionEvent.ACTION_DOWN,
                        /* x= */ 50f,
                        /* y= */ 50f,
                        /* metaState= */ 0);
        mRailLayout.dispatchTouchEvent(downEvent);
        downEvent.recycle();
        verify(
                        onTouchDownListener,
                        times(1).description("Listener should run once on ACTION_DOWN."))
                .run();

        MotionEvent moveEvent =
                MotionEvent.obtain(
                        /* downTime= */ 100L,
                        /* eventTime= */ 150L,
                        /* action= */ MotionEvent.ACTION_MOVE,
                        /* x= */ 55f,
                        /* y= */ 55f,
                        /* metaState= */ 0);
        mRailLayout.dispatchTouchEvent(moveEvent);
        moveEvent.recycle();
        verify(
                        onTouchDownListener,
                        times(1).description(
                                        "Listener should only have run once on ACTION_DOWN (not on"
                                                + " ACTION_MOVE)."))
                .run();

        MotionEvent upEvent =
                MotionEvent.obtain(
                        /* downTime= */ 100L,
                        /* eventTime= */ 200L,
                        /* action= */ MotionEvent.ACTION_UP,
                        /* x= */ 55f,
                        /* y= */ 55f,
                        /* metaState= */ 0);
        mRailLayout.dispatchTouchEvent(upEvent);
        upEvent.recycle();
        verify(
                        onTouchDownListener,
                        times(1).description(
                                        "Listener should only have run once on ACTION_DOWN (not on"
                                                + " ACTION_UP)."))
                .run();
    }

    @Test
    public void testDispatchTouchEvent_SplitMultiTouch_NormalizesDownTimeAcrossGesture() {
        List<Long> observedDownTimes = new ArrayList<>();
        List<Long> observedEventTimes = new ArrayList<>();
        // Records every touch event that passes through mRailLayout.
        mRailLayout.setOnTouchListener(
                (v, event) -> {
                    observedDownTimes.add(event.getDownTime());
                    observedEventTimes.add(event.getEventTime());
                    return true;
                });

        // Simulate a split multi-touch gesture where Finger 1 went down outside the rail at t=1000
        // and Finger 2 touches down on the rail at t=3000. DOWN, MOVE, and UP all have Finger 1's
        // downTime.
        MotionEvent splitDown =
                MotionEvent.obtain(
                        /* downTime= */ 1000L,
                        /* eventTime= */ 3000L,
                        /* action= */ MotionEvent.ACTION_DOWN,
                        /* x= */ 50f,
                        /* y= */ 50f,
                        /* metaState= */ 0);
        mRailLayout.dispatchTouchEvent(splitDown);
        splitDown.recycle();

        MotionEvent splitMove =
                MotionEvent.obtain(
                        /* downTime= */ 1000L,
                        /* eventTime= */ 3050L,
                        /* action= */ MotionEvent.ACTION_MOVE,
                        /* x= */ 52f,
                        /* y= */ 52f,
                        /* metaState= */ 0);
        mRailLayout.dispatchTouchEvent(splitMove);
        splitMove.recycle();

        MotionEvent splitUp =
                MotionEvent.obtain(
                        /* downTime= */ 1000L,
                        /* eventTime= */ 3100L,
                        /* action= */ MotionEvent.ACTION_UP,
                        /* x= */ 52f,
                        /* y= */ 52f,
                        /* metaState= */ 0);
        mRailLayout.dispatchTouchEvent(splitUp);
        splitUp.recycle();

        assertEquals(
                "All events in the split multi-touch gesture (DOWN, MOVE, UP) should have their"
                        + " downTime rewritten from Finger 1's downTime (1000L) to Finger 2's"
                        + " ACTION_DOWN eventTime (3000L).",
                List.of(3000L, 3000L, 3000L),
                observedDownTimes);
        assertEquals(
                "Each event in the split multi-touch gesture should preserve its own eventTime.",
                List.of(3000L, 3050L, 3100L),
                observedEventTimes);

        observedDownTimes.clear();
        observedEventTimes.clear();

        // Subsequent single-pointer gesture with matching downTime and eventTime.
        MotionEvent singleDown =
                MotionEvent.obtain(
                        /* downTime= */ 4000L,
                        /* eventTime= */ 4000L,
                        /* action= */ MotionEvent.ACTION_DOWN,
                        /* x= */ 60f,
                        /* y= */ 60f,
                        /* metaState= */ 0);
        mRailLayout.dispatchTouchEvent(singleDown);
        singleDown.recycle();

        MotionEvent singleUp =
                MotionEvent.obtain(
                        /* downTime= */ 4000L,
                        /* eventTime= */ 4050L,
                        /* action= */ MotionEvent.ACTION_UP,
                        /* x= */ 60f,
                        /* y= */ 60f,
                        /* metaState= */ 0);
        mRailLayout.dispatchTouchEvent(singleUp);
        singleUp.recycle();

        assertEquals(
                "After ACTION_UP resets mSplitTouchDownTime, a subsequent normal 1-finger gesture"
                        + " should keep its original downTime (4000L).",
                List.of(4000L, 4000L),
                observedDownTimes);
        assertEquals(
                "Each event in the subsequent normal 1-finger gesture should preserve its own"
                        + " eventTime.",
                List.of(4000L, 4050L),
                observedEventTimes);
    }

    private void measureAndLayout(View view, int width, int height) {
        view.measure(
                View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(height, View.MeasureSpec.EXACTLY));
        view.layout(0, 0, width, height);
    }
}
