// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.educational_tip;

import static org.junit.Assert.assertEquals;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.CallbackController;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.educational_tip.cards.NtpThemePromoCoordinator;
import org.chromium.chrome.browser.ntp_customization.theme.NtpCustomizationPromoManager;
import org.chromium.chrome.browser.ntp_customization.theme.NtpCustomizationPromoManager.SnackBarState;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

/** Test relating to {@link NtpThemePromoCoordinator} */
@RunWith(BaseRobolectricTestRunner.class)
public class NtpThemePromoCoordinatorUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Runnable mOnModuleClickedCallback;
    @Mock private EducationTipModuleActionDelegate mActionDelegate;
    @Mock private Profile mProfile;

    private NtpThemePromoCoordinator mNtpThemePromoCoordinator;

    @Before
    public void setUp() {
        UserPrefs.setPrefServiceForTesting(mProfile, PrefService.createForTesting());
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mActionDelegate.getProfileSupplier())
                .thenReturn(ObservableSuppliers.createNonNull(mProfile));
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
        assertEquals(
                SnackBarState.PROMO_OPEN,
                NtpCustomizationPromoManager.getForProfile(mProfile).getStateForTesting());
        verify(mActionDelegate).openNtpThemeCustomizationBottomSheet();
        verify(mOnModuleClickedCallback).run();
    }
}
