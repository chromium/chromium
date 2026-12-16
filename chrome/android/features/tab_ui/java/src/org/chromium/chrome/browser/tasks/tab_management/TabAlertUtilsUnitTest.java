// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;

import android.content.Context;
import android.content.res.Resources;
import android.graphics.Color;
import android.view.ContextThemeWrapper;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.tab.MediaState;
import org.chromium.chrome.tab_ui.R;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.tabs.TabAlert;

/** Unit tests for {@link TabAlertUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabAlertUtilsUnitTest {
    private Context mContext;

    @Before
    public void setUp() {
        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
    }

    @Test
    public void testGetTabAlertDrawable() {
        assertEquals(
                R.drawable.volume_up_24dp,
                TabAlertUtils.getTabAlertDrawable(TabAlert.AUDIO_PLAYING));
        assertEquals(
                R.drawable.capture_24dp, TabAlertUtils.getTabAlertDrawable(TabAlert.TAB_CAPTURING));
        assertEquals(Resources.ID_NULL, TabAlertUtils.getTabAlertDrawable(TabAlert.HID_CONNECTED));
        assertEquals(Resources.ID_NULL, TabAlertUtils.getTabAlertDrawable(TabAlert.NONE));
    }

    @Test
    public void testGetTabAlertTintColor() {
        int defaultTint = Color.MAGENTA;
        assertEquals(
                SemanticColorUtils.getColorPrimary(mContext),
                TabAlertUtils.getTabAlertTintColor(
                        mContext, TabAlert.ACTOR_ACCESSING, defaultTint));
        assertEquals(
                mContext.getColor(R.color.tab_recording_alert_color),
                TabAlertUtils.getTabAlertTintColor(
                        mContext, TabAlert.AUDIO_RECORDING, defaultTint));
        assertEquals(
                mContext.getColor(R.color.tab_sharing_alert_color),
                TabAlertUtils.getTabAlertTintColor(mContext, TabAlert.TAB_CAPTURING, defaultTint));
        assertEquals(
                defaultTint,
                TabAlertUtils.getTabAlertTintColor(mContext, TabAlert.AUDIO_PLAYING, defaultTint));
    }

    @Test
    public void testGetTabAlertDescriptionRes() {
        assertEquals(
                R.string.tooltip_tab_alert_state_audio_playing,
                TabAlertUtils.getTabAlertDescriptionRes(TabAlert.AUDIO_PLAYING));
        assertEquals(
                Resources.ID_NULL, TabAlertUtils.getTabAlertDescriptionRes(TabAlert.HID_CONNECTED));
        assertEquals(Resources.ID_NULL, TabAlertUtils.getTabAlertDescriptionRes(TabAlert.NONE));
    }

    @Test
    public void testGetTabAlertPriority() {
        assertEquals(
                TabAlertUtils.MAX_TAB_ALERT_PRIORITY,
                TabAlertUtils.getTabAlertPriority(TabAlert.DESKTOP_CAPTURING));
        assertTrue(
                TabAlertUtils.getTabAlertPriority(TabAlert.MEDIA_RECORDING)
                        > TabAlertUtils.getTabAlertPriority(TabAlert.AUDIO_PLAYING));
        assertEquals(-1, TabAlertUtils.getTabAlertPriority(TabAlert.NONE));
    }

    @Test
    public void testGetMediaStateForAlert() {
        assertEquals(
                MediaState.AUDIBLE, TabAlertUtils.getMediaStateForAlert(TabAlert.AUDIO_PLAYING));
        assertEquals(MediaState.MUTED, TabAlertUtils.getMediaStateForAlert(TabAlert.AUDIO_MUTING));
        assertEquals(
                MediaState.RECORDING,
                TabAlertUtils.getMediaStateForAlert(TabAlert.AUDIO_RECORDING));
        assertEquals(
                MediaState.RECORDING,
                TabAlertUtils.getMediaStateForAlert(TabAlert.MEDIA_RECORDING));
        assertEquals(
                MediaState.RECORDING,
                TabAlertUtils.getMediaStateForAlert(TabAlert.VIDEO_RECORDING));
        assertEquals(
                MediaState.SHARING, TabAlertUtils.getMediaStateForAlert(TabAlert.TAB_CAPTURING));
        assertEquals(
                MediaState.SHARING,
                TabAlertUtils.getMediaStateForAlert(TabAlert.DESKTOP_CAPTURING));
        assertEquals(
                MediaState.PICTURE_IN_PICTURE,
                TabAlertUtils.getMediaStateForAlert(TabAlert.PIP_PLAYING));
        assertEquals(MediaState.NONE, TabAlertUtils.getMediaStateForAlert(TabAlert.NONE));
    }
}
