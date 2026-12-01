// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.os.Bundle;
import android.os.Parcel;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.TimeUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.omnibox.OmniboxMetrics.ImeActionKeyDownTimestampStatus;

/** Unit tests for {@link ImeActionKeyDownSignal}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ImeActionKeyDownSignalUnitTest {
    private static final String HOST_PACKAGE = "com.example.browser";
    private static final String OPT_IN = "com.example.browser.sendImeActionKeyDown";
    private static final long ELAPSED_SINCE_DOWN_MS = 80L;

    @Rule public final FakeTimeTestRule mFakeTime = new FakeTimeTestRule();

    @Test
    public void appendOptIn_usesHostPackage() {
        assertEquals(OPT_IN, ImeActionKeyDownSignal.appendOptIn(null, HOST_PACKAGE));
        assertEquals(OPT_IN, ImeActionKeyDownSignal.appendOptIn("", HOST_PACKAGE));
    }

    @Test
    public void appendOptIn_preservesExistingOptions() {
        assertEquals(
                "a=true,b," + OPT_IN, ImeActionKeyDownSignal.appendOptIn("a=true,b", HOST_PACKAGE));
    }

    @Test
    public void isCommand_acceptsAnyImePackage() {
        assertTrue(ImeActionKeyDownSignal.isCommand("com.example.ime.IME_ACTION_KEY_DOWN"));
        assertTrue(
                ImeActionKeyDownSignal.isCommand(
                        "com.google.android.inputmethod.latin.IME_ACTION_KEY_DOWN"));
        assertTrue(
                ImeActionKeyDownSignal.isCommand(
                        "com.google.android.inputmethod.latin.dev.IME_ACTION_KEY_DOWN"));
        assertTrue(ImeActionKeyDownSignal.isCommand("ime.IME_ACTION_KEY_DOWN"));
    }

    @Test
    public void isCommand_rejectsMalformedActions() {
        assertFalse(ImeActionKeyDownSignal.isCommand(null));
        assertFalse(ImeActionKeyDownSignal.isCommand(""));
        assertFalse(ImeActionKeyDownSignal.isCommand("IME_ACTION_KEY_DOWN"));
        assertFalse(ImeActionKeyDownSignal.isCommand(".IME_ACTION_KEY_DOWN"));
        assertFalse(ImeActionKeyDownSignal.isCommand("com.example.imeIME_ACTION_KEY_DOWN"));
        assertFalse(ImeActionKeyDownSignal.isCommand("com.example.ime.IME_ACTION_KEY_DOWN.x"));
        assertFalse(ImeActionKeyDownSignal.isCommand("com.example.ime.ime_action_key_down"));
        assertFalse(ImeActionKeyDownSignal.isCommand("com.example.ime.OTHER_COMMAND"));
    }

    @Test
    public void getDownTimeMs_validTime() {
        long downTimeMs = TimeUtils.uptimeMillis();
        mFakeTime.advanceMillis(ELAPSED_SINCE_DOWN_MS);
        long nowMs = TimeUtils.uptimeMillis();
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecordTimes(
                                OmniboxMetrics.HISTOGRAM_IME_ACTION_KEY_DOWN_TIMESTAMP_STATUS,
                                ImeActionKeyDownTimestampStatus.VALID,
                                2)
                        .build();

        assertEquals(
                Long.valueOf(downTimeMs),
                ImeActionKeyDownSignal.getDownTimeMs(createData(downTimeMs)));
        assertEquals(Long.valueOf(nowMs), ImeActionKeyDownSignal.getDownTimeMs(createData(nowMs)));
        histogramWatcher.assertExpected();
    }

    @Test
    public void getDownTimeMs_nullBundle() {
        var histogramWatcher =
                expectTimestampStatus(ImeActionKeyDownTimestampStatus.MISSING_OR_MALFORMED_BUNDLE);

        assertNull(ImeActionKeyDownSignal.getDownTimeMs(null));
        histogramWatcher.assertExpected();
    }

    @Test
    public void getDownTimeMs_malformedBundle() {
        var histogramWatcher =
                expectTimestampStatus(ImeActionKeyDownTimestampStatus.MISSING_OR_MALFORMED_BUNDLE);
        Parcel parcel = Parcel.obtain();
        try {
            // Craft a parcelled Bundle with a valid header and an unknown value type so unparcel()
            // throws on all SDK levels (including SDK 33+ with lazy value unparcelling).
            parcel.writeInt(0); // placeholder for payload length
            parcel.writeInt(0x4C444E42); // BaseBundle.BUNDLE_MAGIC
            int startPos = parcel.dataPosition();
            parcel.writeInt(1); // 1 entry
            parcel.writeString(ImeActionKeyDownSignal.EXTRA_DOWN_TIME_MS);
            parcel.writeInt(999); // unknown Parcel value type
            int payloadLength = parcel.dataPosition() - startPos;
            parcel.setDataPosition(0);
            parcel.writeInt(payloadLength);
            parcel.setDataPosition(0);
            Bundle malformed = Bundle.CREATOR.createFromParcel(parcel);

            assertNull(ImeActionKeyDownSignal.getDownTimeMs(malformed));
        } finally {
            parcel.recycle();
        }
        histogramWatcher.assertExpected();
    }

    @Test
    public void getDownTimeMs_missingTimestamp() {
        var histogramWatcher =
                expectTimestampStatus(ImeActionKeyDownTimestampStatus.MISSING_TIMESTAMP);

        assertNull(ImeActionKeyDownSignal.getDownTimeMs(new Bundle()));
        histogramWatcher.assertExpected();
    }

    @Test
    public void getDownTimeMs_nonPositiveTimestamp() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecordTimes(
                                OmniboxMetrics.HISTOGRAM_IME_ACTION_KEY_DOWN_TIMESTAMP_STATUS,
                                ImeActionKeyDownTimestampStatus.NON_POSITIVE,
                                2)
                        .build();

        assertNull(ImeActionKeyDownSignal.getDownTimeMs(createData(0L)));
        assertNull(ImeActionKeyDownSignal.getDownTimeMs(createData(-1L)));
        histogramWatcher.assertExpected();
    }

    @Test
    public void getDownTimeMs_futureTimestamp() {
        var histogramWatcher = expectTimestampStatus(ImeActionKeyDownTimestampStatus.IN_FUTURE);

        assertNull(ImeActionKeyDownSignal.getDownTimeMs(createData(TimeUtils.uptimeMillis() + 1L)));
        histogramWatcher.assertExpected();
    }

    @Test
    public void getDownTimeMs_wrongType() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecordTimes(
                                OmniboxMetrics.HISTOGRAM_IME_ACTION_KEY_DOWN_TIMESTAMP_STATUS,
                                ImeActionKeyDownTimestampStatus.NOT_A_LONG,
                                3)
                        .build();

        Bundle intData = new Bundle();
        intData.putInt(ImeActionKeyDownSignal.EXTRA_DOWN_TIME_MS, 1);
        Bundle stringData = new Bundle();
        stringData.putString(ImeActionKeyDownSignal.EXTRA_DOWN_TIME_MS, "1");
        Bundle nullValueData = new Bundle();
        nullValueData.putString(ImeActionKeyDownSignal.EXTRA_DOWN_TIME_MS, null);

        assertNull(ImeActionKeyDownSignal.getDownTimeMs(intData));
        assertNull(ImeActionKeyDownSignal.getDownTimeMs(stringData));
        assertNull(ImeActionKeyDownSignal.getDownTimeMs(nullValueData));
        histogramWatcher.assertExpected();
    }

    private static HistogramWatcher expectTimestampStatus(
            @ImeActionKeyDownTimestampStatus int status) {
        return HistogramWatcher.newSingleRecordWatcher(
                OmniboxMetrics.HISTOGRAM_IME_ACTION_KEY_DOWN_TIMESTAMP_STATUS, status);
    }

    private static Bundle createData(long downTimeMs) {
        Bundle data = new Bundle();
        data.putLong(ImeActionKeyDownSignal.EXTRA_DOWN_TIME_MS, downTimeMs);
        return data;
    }
}
