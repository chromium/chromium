// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base;

import static org.junit.Assert.assertEquals;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.content.ContextWrapper;
import android.os.BatteryManager;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;

/** Unit tests for {@link PowerMonitor}. */
@RunWith(BaseRobolectricTestRunner.class)
public class PowerMonitorTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BatteryManager mBatteryManager;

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
}
