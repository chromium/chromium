// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.educational_tip;

import static org.junit.Assert.assertEquals;
import static org.mockito.Mockito.verify;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.CallbackController;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.educational_tip.cards.NtpThemePromoCoordinator;
import org.chromium.chrome.browser.ntp_customization.theme.NtpCustomizationPromoManager;
import org.chromium.chrome.browser.ntp_customization.theme.NtpCustomizationPromoManager.SnackBarState;

/** Test relating to {@link NtpThemePromoCoordinator} */
@RunWith(BaseRobolectricTestRunner.class)
public class NtpThemePromoCoordinatorUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Runnable mOnModuleClickedCallback;
    @Mock private EducationTipModuleActionDelegate mActionDelegate;

    private NtpThemePromoCoordinator mNtpThemePromoCoordinator;

    @Before
    public void setUp() {
        mNtpThemePromoCoordinator =
                new NtpThemePromoCoordinator(
                        mOnModuleClickedCallback, new CallbackController(), mActionDelegate);
    }

    @After
    public void tearDown() {
        NtpCustomizationPromoManager.resetForTesting();
    }

    @Test
    public void testClickNtpThemePromoCard() {
        mNtpThemePromoCoordinator.onCardClicked();
        assertEquals(SnackBarState.PROMO_OPEN, NtpCustomizationPromoManager.getStateForTesting());
        verify(mActionDelegate).openNtpThemeCustomizationBottomSheet();
        verify(mOnModuleClickedCallback).run();
    }
}
