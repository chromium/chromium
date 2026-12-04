// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.verify;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.view.PointerIcon;
import android.view.View;
import android.widget.ImageButton;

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
import org.chromium.components.browser_ui.widget.floating_pill.FloatingPillView;

/** Unit tests for {@link TtcVoicePlateView}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(manifest = Config.NONE)
public class TtcVoicePlateViewTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private View.OnClickListener mOnClickListener;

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
    public void testCloseButton() {
        ImageButton close = mPlate.getCloseButtonForTesting();
        String closeLabel = mActivity.getString(R.string.close);
        assertEquals(closeLabel, close.getContentDescription());
        assertEquals(closeLabel, close.getTooltipText());

        // At the end of the pill, as on desktop.
        FloatingPillView pill = mPlate.getPillForTesting();
        assertSame(close, pill.getChildAt(pill.getChildCount() - 1));

        mPlate.setOnCloseClickListener(mOnClickListener);
        close.performClick();
        verify(mOnClickListener).onClick(close);
    }

    @Test
    public void testSaveTraceButton() {
        ImageButton saveTrace = mPlate.getSaveTraceButtonForTesting();
        String saveTraceLabel = mActivity.getString(R.string.ttc_voice_plate_save_trace);
        assertEquals(saveTraceLabel, saveTrace.getContentDescription());
        assertEquals(saveTraceLabel, saveTrace.getTooltipText());

        // Between the mute and close buttons, as on desktop.
        FloatingPillView pill = mPlate.getPillForTesting();
        int index = pill.indexOfChild(saveTrace);
        assertSame(mPlate.getPauseButtonForTesting(), pill.getChildAt(index - 1));
        assertSame(mPlate.getCloseButtonForTesting(), pill.getChildAt(index + 1));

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
