// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.apptabs;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;

/** Unit tests for {@link TabbedCctAccountUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabbedCctAccountUtilsUnitTest {
    private static final String ACCOUNT_A = "a@example.com";
    private static final String ACCOUNT_B = "b@example.com";

    @Test
    public void isSameAccount_treatsNullAndEmptyAsDefaultAccount() {
        assertTrue(TabbedCctAccountUtils.isSameAccount(null, null));
        assertTrue(TabbedCctAccountUtils.isSameAccount(null, ""));
        assertTrue(TabbedCctAccountUtils.isSameAccount("", null));
        assertFalse(TabbedCctAccountUtils.isSameAccount(null, ACCOUNT_A));
        assertFalse(TabbedCctAccountUtils.isSameAccount(ACCOUNT_A, ""));
    }

    @Test
    public void isSameAccount_comparesNonEmptyAccountIds() {
        assertTrue(TabbedCctAccountUtils.isSameAccount(ACCOUNT_A, ACCOUNT_A));
        assertFalse(TabbedCctAccountUtils.isSameAccount(ACCOUNT_A, ACCOUNT_B));
    }
}
