// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.app.Application;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.Intent;
import android.os.BatteryManager;
import android.os.Looper;
import android.os.PowerManager;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.shadows.ShadowPowerManager;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;

import java.util.List;

/** Unit tests for {@link PowerMonitor}. */
@RunWith(BaseRobolectricTestRunner.class)
public class PowerMonitorTest {
    @Rule public MockitoRule mockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private BatteryManager mBatteryManager;
    @Mock private PowerMonitor.Natives mNativeMock;

    private ShadowPowerManager mShadowPowerManager;

    @Before
    public void setUp() {
        PowerMonitorJni.setInstanceForTesting(mNativeMock);
        PowerManager powerManager =
                (PowerManager)
                        ContextUtils.getApplicationContext()
                                .getSystemService(Context.POWER_SERVICE);
        mShadowPowerManager = shadowOf(powerManager);
    }

    private static void setBatteryManager(BatteryManager batteryManager) {
        Context appContext = ContextUtils.getApplicationContext();
        ContextUtils.initApplicationContextForTests(
                new ContextWrapper(appContext) {
                    @Override
                    public Object getSystemService(String name) {
                        if (Context.BATTERY_SERVICE.equals(name)) {
                            return batteryManager;
                        }
                        return super.getSystemService(name);
                    }
                });
    }

    @Test
    public void testGetRemainingBatteryCapacity_validReading() {
        setBatteryManager(mBatteryManager);
        when(mBatteryManager.getIntProperty(BatteryManager.BATTERY_PROPERTY_CHARGE_COUNTER))
                .thenReturn(4_500_000);
        assertEquals(4_500_000, PowerMonitor.getRemainingBatteryCapacityImpl());
    }

    @Test
    public void testGetRemainingBatteryCapacity_integerMinValue() {
        setBatteryManager(mBatteryManager);
        when(mBatteryManager.getIntProperty(BatteryManager.BATTERY_PROPERTY_CHARGE_COUNTER))
                .thenReturn(Integer.MIN_VALUE);
        assertEquals(0, PowerMonitor.getRemainingBatteryCapacityImpl());
    }

    @Test
    public void testGetRemainingBatteryCapacity_negativeReading() {
        setBatteryManager(mBatteryManager);
        when(mBatteryManager.getIntProperty(BatteryManager.BATTERY_PROPERTY_CHARGE_COUNTER))
                .thenReturn(-1);
        assertEquals(0, PowerMonitor.getRemainingBatteryCapacityImpl());
    }

    @Test
    public void testGetRemainingBatteryCapacity_nullBatteryManager() {
        setBatteryManager(null);
        assertEquals(0, PowerMonitor.getRemainingBatteryCapacityImpl());
    }

    // Verifies that PowerMonitor.create() delivers an initially enabled OS power-save state
    // asynchronously on the UI thread after background registration completes.
    @Test
    public void testInitialPowerSaverModeEnabled_deliveredAsynchronously() {
        mShadowPowerManager.setIsPowerSaveMode(true);

        PowerMonitor.create();

        assertFalse(PowerMonitor.isPowerSaveMode());
        verify(mNativeMock, never()).onPowerSaverModeChanged(anyBoolean());

        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(PowerMonitor.isPowerSaveMode());
        verify(mNativeMock).onPowerSaverModeChanged(true);
        verify(mNativeMock, never()).onPowerSaverModeChanged(false);
    }

    // Verifies that an initial disabled OS power-save state skips the UI notification task when
    // async initialization finishes.
    @Test
    public void testInitialPowerSaverModeDisabled_doesNotNotifyNative() {
        mShadowPowerManager.setIsPowerSaveMode(false);

        PowerMonitor.create();
        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(PowerMonitor.isPowerSaveMode());
        verify(mNativeMock, never()).onPowerSaverModeChanged(anyBoolean());
    }

    // Verifies that ACTION_POWER_SAVE_MODE_CHANGED updates power-save state without falsely
    // triggering the shared receiver's battery-charging callback.
    @Test
    public void testPowerSaveModeBroadcast_updatesStateWithoutBatteryChargingCallback() {
        mShadowPowerManager.setIsPowerSaveMode(false);
        PowerMonitor.create();
        RobolectricUtil.runAllBackgroundAndUi();
        clearInvocations(mNativeMock);
        mShadowPowerManager.setIsPowerSaveMode(true);

        sendBroadcast(new Intent(PowerManager.ACTION_POWER_SAVE_MODE_CHANGED));

        assertTrue(PowerMonitor.isPowerSaveMode());
        verify(mNativeMock).onPowerSaverModeChanged(true);
        verify(mNativeMock, never()).onBatteryChargingChanged();
    }

    // Verifies that a live broadcast arriving before the posted startup task runs prevents the
    // stale initial PowerManager snapshot from overwriting the newer state.
    @Test
    public void testEarlyBroadcast_suppressesStalePostedInitialState() {
        mShadowPowerManager.setIsPowerSaveMode(true);
        PowerMonitor.create();
        RobolectricUtil.runOneBackgroundTask();
        mShadowPowerManager.setIsPowerSaveMode(false);

        dispatchBroadcastSynchronously(new Intent(PowerManager.ACTION_POWER_SAVE_MODE_CHANGED));
        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(PowerMonitor.isPowerSaveMode());
        verify(mNativeMock).onPowerSaverModeChanged(false);
        verify(mNativeMock, never()).onPowerSaverModeChanged(true);
        verify(mNativeMock, never()).onBatteryChargingChanged();
    }

    // Verifies that charging-state broadcasts on the shared receiver do not spuriously fire
    // power-save notifications.
    @Test
    public void testPowerDisconnectedBroadcast_doesNotNotifyPowerSaverMode() {
        PowerMonitor.create();
        RobolectricUtil.runAllBackgroundAndUi();
        clearInvocations(mNativeMock);

        sendBroadcast(new Intent(Intent.ACTION_POWER_DISCONNECTED));

        verify(mNativeMock).onBatteryChargingChanged();
        verify(mNativeMock, never()).onPowerSaverModeChanged(anyBoolean());
    }

    private void sendBroadcast(Intent intent) {
        ContextUtils.getApplicationContext().sendBroadcast(intent);
        shadowOf(Looper.getMainLooper()).runToEndOfTasks();
    }

    private void dispatchBroadcastSynchronously(Intent intent) {
        Application app = ApplicationProvider.getApplicationContext();
        List<BroadcastReceiver> receivers = shadowOf(app).getReceiversForIntent(intent);
        assertFalse(receivers.isEmpty());
        for (BroadcastReceiver receiver : receivers) {
            receiver.onReceive(app, intent);
        }
    }
}
