// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.contextualsearch;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.components.prefs.PrefService;

/** Tests for {@link DisableablePromoTapCounter}. */
@RunWith(BaseRobolectricTestRunner.class)
public class DisableablePromoTapCounterTest {
    private final PrefService mPrefService = PrefService.createForTesting();

    @Test
    public void testDefaultIsEnabledWithZeroCount() {
        DisableablePromoTapCounter counter = new DisableablePromoTapCounter(mPrefService);
        assertTrue(counter.isEnabled());
        assertEquals(0, counter.getCount());
    }

    @Test
    public void testIncrementIsStoredInPrefs() {
        DisableablePromoTapCounter counter = new DisableablePromoTapCounter(mPrefService);
        counter.increment();
        counter.increment();
        assertEquals(2, counter.getCount());
        assertEquals(2, mPrefService.getInteger(Pref.CONTEXTUAL_SEARCH_TAP_TRIGGERED_PROMO_COUNT));

        // A new counter reads the stored value.
        assertEquals(2, new DisableablePromoTapCounter(mPrefService).getCount());
    }

    @Test
    public void testDisableKeepsCount() {
        DisableablePromoTapCounter counter = new DisableablePromoTapCounter(mPrefService);
        counter.increment();
        counter.disable();
        assertFalse(counter.isEnabled());
        assertEquals(1, counter.getCount());

        DisableablePromoTapCounter reloaded = new DisableablePromoTapCounter(mPrefService);
        assertFalse(reloaded.isEnabled());
        assertEquals(1, reloaded.getCount());

        reloaded.reset();
        assertTrue(reloaded.isEnabled());
        assertEquals(0, mPrefService.getInteger(Pref.CONTEXTUAL_SEARCH_TAP_TRIGGERED_PROMO_COUNT));
    }
}
