// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.verify;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.graphics.drawable.LayerDrawable;
import android.view.PointerIcon;
import android.view.View;
import android.widget.CompoundButton;
import android.widget.ImageButton;
import android.widget.ListView;

import androidx.core.content.res.ResourcesCompat;
import androidx.core.view.ViewCompat;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.components.browser_ui.widget.BrowserUiListMenuUtils;
import org.chromium.components.browser_ui.widget.floating_pill.FloatingPillView;
import org.chromium.ui.listmenu.BasicListMenu;
import org.chromium.ui.listmenu.ListItemType;
import org.chromium.ui.listmenu.ListMenuHost;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.widget.AnchoredPopupWindow;
import org.chromium.ui.widget.AnchoredPopupWindow.HorizontalOrientation;

/** Unit tests for {@link TtcVoicePlateView}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(manifest = Config.NONE)
public class TtcVoicePlateViewTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private View.OnClickListener mOnClickListener;
    @Mock private View.OnClickListener mOnPinToToolbarClickListener;
    @Mock private View.OnClickListener mOnSettingsClickListener;
    @Mock private View.OnClickListener mOnCaptionsClickListener;

    private Activity mActivity;
    private TtcVoicePlateView mPlate;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mPlate = TtcVoicePlateView.create(mActivity);
    }

    @Test
    public void testCreatedHidden() {
        View view = mPlate.getView();
        assertSame(mPlate.getPillForTesting(), view);
        assertNull(view.getParent());
        assertEquals(View.GONE, view.getVisibility());

        mPlate.setVisible(true);
        assertEquals(View.VISIBLE, view.getVisibility());
        mPlate.setVisible(false);
        assertEquals(View.GONE, view.getVisibility());
    }

    @Test
    public void testWaveform() {
        TtcWaveformView waveform = (TtcWaveformView) mPlate.getWaveformForTesting();
        mPlate.setWaveformMode(TtcWaveformView.Mode.ACTIVE);
        assertEquals(TtcWaveformView.Mode.ACTIVE, waveform.getModeForTesting());

        mPlate.setWaveformMode(TtcWaveformView.Mode.IDLE);
        assertEquals(TtcWaveformView.Mode.IDLE, waveform.getModeForTesting());
    }

    @Test
    public void testPauseButton() {
        ImageButton pause = mPlate.getPauseButtonForTesting();
        String pauseLabel = mActivity.getString(R.string.ttc_voice_plate_mute);
        assertEquals(pauseLabel, pause.getContentDescription());
        assertEquals(pauseLabel, pause.getTooltipText());
        assertEquals(
                PointerIcon.getSystemIcon(mActivity, PointerIcon.TYPE_HAND),
                pause.getPointerIcon());

        mPlate.setOnPauseClickListener(mOnClickListener);
        pause.performClick();
        verify(mOnClickListener).onClick(pause);

        mPlate.setPauseEnabled(false);
        assertFalse(pause.isEnabled());
        // Looks disabled too.
        assertEquals(
                ResourcesCompat.getFloat(
                        mActivity.getResources(), org.chromium.ui.R.dimen.default_disabled_alpha),
                pause.getAlpha(),
                0f);

        mPlate.setPauseEnabled(true);
        assertTrue(pause.isEnabled());
        assertEquals(1f, pause.getAlpha(), 0f);
    }

    @Test
    public void testMenuButton() {
        ImageButton menu = mPlate.getMenuButtonForTesting();
        String menuLabel = mActivity.getString(R.string.ttc_voice_plate_more_options);
        assertEquals(menuLabel, menu.getContentDescription());
        assertEquals(menuLabel, menu.getTooltipText());

        // At the end of the pill.
        FloatingPillView pill = mPlate.getPillForTesting();
        assertSame(menu, pill.getChildAt(pill.getChildCount() - 1));
        // Its ripple draws outside the button, as the other pill buttons' do.
        assertTrue(menu.getBackground().isProjected());
        // The ripple still invalidates through the layer, so that its hover and focus highlights
        // animate.
        assertNotNull(((LayerDrawable) menu.getBackground()).getDrawable(1).getCallback());

        mActivity.setContentView(mPlate.getView());
        mPlate.setVisible(true);
        AnchoredPopupWindow[] popup = new AnchoredPopupWindow[1];
        ListMenuHost.setMenuChangedListenerForTesting(
                menuPopup -> {
                    popup[0] = menuPopup;
                    return menuPopup;
                });
        assertFalse(menu.isActivated());
        menu.performClick();
        assertTrue(mPlate.getMenuHostForTesting().isMenuShowing());
        // As on desktop: below the button, towards its end, and a click outside the menu only
        // closes it. The button is highlighted while it shows.
        assertFalse(popup[0].isVerticalOverlapAnchorForTesting());
        assertEquals(
                HorizontalOrientation.LAYOUT_DIRECTION,
                popup[0].getPreferredHorizontalOrientationForTesting());
        assertTrue(popup[0].isTouchModalForTesting());
        assertTrue(menu.isActivated());

        // The menu goes away with the plate, e.g. when the session ends.
        mPlate.setVisible(false);
        assertFalse(mPlate.getMenuHostForTesting().isMenuShowing());
        assertFalse(menu.isActivated());
    }

    @Test
    public void testMenuItems() {
        mPlate.setOnCaptionsClickListener(mOnCaptionsClickListener);
        mPlate.setOnPinToToolbarClickListener(mOnPinToToolbarClickListener);
        mPlate.setOnSettingsClickListener(mOnSettingsClickListener);
        mPlate.setOnCloseClickListener(mOnClickListener);

        ModelList items = mPlate.createMenuItems();
        assertEquals(5, items.size());
        ListItem captions = items.get(0);
        assertEquals(BrowserUiListMenuUtils.MENU_ITEM_WITH_SWITCH, captions.type);
        assertEquals(
                R.string.ttc_overflow_menu_captions,
                captions.model.get(ListMenuItemProperties.TITLE_ID));
        assertEquals(
                R.drawable.ic_ttc_closed_caption_24dp,
                captions.model.get(ListMenuItemProperties.START_ICON_ID));
        assertFalse(captions.model.get(ListMenuItemProperties.CHECKED));
        assertMenuItem(
                items.get(1),
                R.string.ttc_overflow_menu_pin,
                R.drawable.ic_keep_24dp,
                mOnPinToToolbarClickListener);
        assertEquals(ListItemType.DIVIDER, items.get(2).type);
        assertMenuItem(
                items.get(3),
                R.string.ttc_overflow_menu_settings,
                R.drawable.ic_settings_24dp,
                mOnSettingsClickListener);
        assertMenuItem(
                items.get(4),
                R.string.ttc_overflow_menu_close,
                R.drawable.btn_close,
                mOnClickListener);

        // Clicking an item in the menu runs its listener.
        BasicListMenu menu = mPlate.createMenu();
        menu.clickItemForTesting(1);
        verify(mOnPinToToolbarClickListener).onClick(any());
        menu.clickItemForTesting(3);
        verify(mOnSettingsClickListener).onClick(any());
        menu.clickItemForTesting(4);
        verify(mOnClickListener).onClick(any());
    }

    @Test
    public void testCaptionsSwitch() {
        mPlate.setOnCaptionsClickListener(mOnCaptionsClickListener);
        BasicListMenu menu = mPlate.createMenu();
        ListView list = menu.getListView();
        View row = list.getAdapter().getView(0, null, list);
        CompoundButton captionsSwitch = row.findViewById(R.id.menu_item_switch);
        assertFalse(captionsSwitch.isChecked());

        row.performClick();
        verify(mOnCaptionsClickListener).onClick(any());
        // The switch follows whether captions are on, including while the menu shows.
        mPlate.setCaptionsEnabled(true);
        assertTrue(captionsSwitch.isChecked());
        assertTrue(mPlate.createMenuItems().get(0).model.get(ListMenuItemProperties.CHECKED));
    }

    @Test
    public void testMenuOffersToUnpinWhilePinned() {
        mPlate.setOnPinToToolbarClickListener(mOnPinToToolbarClickListener);
        mPlate.setPinnedToToolbar(true);
        // Opens the same settings as "Pin to toolbar".
        assertMenuItem(
                mPlate.createMenuItems().get(1),
                R.string.ttc_overflow_menu_unpin,
                R.drawable.ic_keep_off_24dp,
                mOnPinToToolbarClickListener);

        mPlate.setPinnedToToolbar(false);
        assertMenuItem(
                mPlate.createMenuItems().get(1),
                R.string.ttc_overflow_menu_pin,
                R.drawable.ic_keep_24dp,
                mOnPinToToolbarClickListener);
    }

    private static void assertMenuItem(
            ListItem item, int titleId, int iconId, View.OnClickListener listener) {
        assertEquals(ListItemType.MENU_ITEM, item.type);
        assertEquals(titleId, item.model.get(ListMenuItemProperties.TITLE_ID));
        assertEquals(iconId, item.model.get(ListMenuItemProperties.START_ICON_ID));
        assertSame(listener, item.model.get(ListMenuItemProperties.CLICK_LISTENER));
    }

    @Test
    public void testSaveTraceButton() {
        ImageButton saveTrace = mPlate.getSaveTraceButtonForTesting();
        String saveTraceLabel = mActivity.getString(R.string.ttc_voice_plate_save_trace);
        assertEquals(saveTraceLabel, saveTrace.getContentDescription());
        assertEquals(saveTraceLabel, saveTrace.getTooltipText());

        // Between the mute and menu buttons, as on desktop.
        FloatingPillView pill = mPlate.getPillForTesting();
        int index = pill.indexOfChild(saveTrace);
        assertSame(mPlate.getPauseButtonForTesting(), pill.getChildAt(index - 1));
        assertSame(mPlate.getMenuButtonForTesting(), pill.getChildAt(index + 1));

        // Only shown while it can save a trace.
        assertEquals(View.GONE, saveTrace.getVisibility());
        mPlate.setOnSaveTraceClickListener(mOnClickListener);
        assertEquals(View.VISIBLE, saveTrace.getVisibility());
        saveTrace.performClick();
        verify(mOnClickListener).onClick(saveTrace);

        mPlate.setOnSaveTraceClickListener(null);
        assertEquals(View.GONE, saveTrace.getVisibility());
    }

    @Test
    public void testMutedShowsUnmute() {
        ImageButton pause = mPlate.getPauseButtonForTesting();
        String unmuteLabel = mActivity.getString(R.string.ttc_voice_plate_unmute);
        assertFalse(pause.isActivated());

        // As on desktop: a crossed-out microphone, in the error color (activated).
        mPlate.setMicMuted(true);
        assertEquals(unmuteLabel, pause.getContentDescription());
        assertEquals(unmuteLabel, pause.getTooltipText());
        assertEquals(
                R.drawable.ic_mic_off_white_24dp,
                shadowOf(pause.getDrawable()).getCreatedFromResId());
        assertTrue(pause.isActivated());

        mPlate.setMicMuted(false);
        assertEquals(
                mActivity.getString(R.string.ttc_voice_plate_mute), pause.getContentDescription());
        assertEquals(
                R.drawable.ic_mic_white_24dp, shadowOf(pause.getDrawable()).getCreatedFromResId());
        assertFalse(pause.isActivated());
    }

    @Test
    public void testStatusReportedToAccessibility() {
        FloatingPillView pill = mPlate.getPillForTesting();
        View waveform = mPlate.getWaveformForTesting();
        String title = mActivity.getString(R.string.ttc_voice_plate_title);
        assertEquals(title, ViewCompat.getAccessibilityPaneTitle(pill));
        // Screen readers can focus the waveform, and hear the status as it changes. The pill,
        // which also holds the pause button, isn't a live region.
        assertEquals(title, waveform.getContentDescription());
        assertTrue(ViewCompat.isScreenReaderFocusable(waveform));
        assertEquals(
                ViewCompat.ACCESSIBILITY_LIVE_REGION_POLITE,
                ViewCompat.getAccessibilityLiveRegion(waveform));
        assertEquals(
                ViewCompat.ACCESSIBILITY_LIVE_REGION_NONE,
                ViewCompat.getAccessibilityLiveRegion(pill));

        mPlate.setStatusText(R.string.ttc_session_listening);
        assertEquals(
                mActivity.getString(R.string.ttc_session_listening),
                ViewCompat.getStateDescription(waveform));
    }
}
