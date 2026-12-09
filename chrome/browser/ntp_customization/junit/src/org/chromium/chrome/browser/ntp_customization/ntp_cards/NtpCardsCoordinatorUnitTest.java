// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp_customization.ntp_cards;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType.SINGLE_TAB;

import android.content.Context;
import android.view.ContextThemeWrapper;
import android.view.View;
import android.view.ViewGroup;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.magic_stack.HomeModulesConfigManager;
import org.chromium.chrome.browser.magic_stack.HomeModulesConfigManager.HomeModulesStateListener;
import org.chromium.chrome.browser.magic_stack.ModuleRegistry;
import org.chromium.chrome.browser.ntp_customization.BottomSheetDelegate;
import org.chromium.chrome.browser.ntp_customization.R;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.browser_ui.widget.MaterialSwitchWithText;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

import java.util.List;

/** Unit tests for {@link NtpCardsCoordinator} */
@RunWith(BaseRobolectricTestRunner.class)
public class NtpCardsCoordinatorUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BottomSheetDelegate mBottomSheetDelegate;
    @Mock private Profile mProfile;
    @Mock private NtpCardsMediator mMediator;
    @Mock private HomeModulesConfigManager mHomeModulesConfigManager;
    @Mock private ModuleRegistry mModuleRegistry;
    @Mock private PrefService mPrefService;
    @Captor private ArgumentCaptor<HomeModulesStateListener> mListener;

    private NtpCardsCoordinator mCoordinator;
    private Context mContext;

    @Before
    public void setUp() {
        mContext =
                new ContextThemeWrapper(
                        ContextUtils.getApplicationContext(), R.style.Theme_BrowserUI_DayNight);
        HomeModulesConfigManager.setInstanceForTesting(mHomeModulesConfigManager);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        UserPrefs.setPrefServiceForTesting(mProfile, mPrefService);
        mCoordinator =
                new NtpCardsCoordinator(
                        mContext,
                        mBottomSheetDelegate,
                        ObservableSuppliers.createNonNull(mProfile),
                        mModuleRegistry);
    }

    @Test
    public void testAddsAndRemovesObserver() {
        verify(mHomeModulesConfigManager).addListener(mListener.capture());

        mCoordinator.destroy();
        verify(mHomeModulesConfigManager).removeListener(mListener.getValue());
    }

    @Test
    public void testObserverRespondsToSignal() {
        verify(mHomeModulesConfigManager).addListener(mListener.capture());

        mCoordinator.setMediatorForTesting(mMediator);

        mListener.getValue().allCardsConfigChanged(true);
        verify(mMediator).onAllCardsConfigChanged(true);

        mListener.getValue().allCardsConfigChanged(false);
        verify(mMediator).onAllCardsConfigChanged(false);
    }

    @Test
    public void testConstructor() {
        assertNotNull(mCoordinator.getMediatorForTesting());
    }

    @Test
    public void testDestroy() {
        NtpCardsMediator mediator = mock(NtpCardsMediator.class);
        mCoordinator.setMediatorForTesting(mediator);

        mCoordinator.destroy();
        verify(mediator).destroy();
    }

    @Test
    public void testOnAllCardsConfigChanged() {
        NtpCardsMediator mediator = mock(NtpCardsMediator.class);
        mCoordinator.setMediatorForTesting(mediator);

        mCoordinator.onAllCardsConfigChanged(true);
        verify(mediator).onAllCardsConfigChanged(true);

        mCoordinator.onAllCardsConfigChanged(false);
        verify(mediator).onAllCardsConfigChanged(false);
    }

    @Test
    public void testToggleVisibility() {
        View view = mCoordinator.getViewForTesting();
        assertEquals(View.VISIBLE, view.findViewById(R.id.cards_switch_button).getVisibility());
        assertEquals(View.VISIBLE, view.findViewById(R.id.cards_section_title).getVisibility());
        assertTrue(view.findViewById(R.id.cards_switch_button).isEnabled());
        assertEquals(
                View.GONE, view.findViewById(R.id.cards_managed_disclaimer_text).getVisibility());
    }

    @Test
    public void testSwitchesShowUserPrefs() {
        when(mHomeModulesConfigManager.getPrefAllCardsEnabled()).thenReturn(true);
        when(mHomeModulesConfigManager.getPrefModuleTypeEnabled(SINGLE_TAB)).thenReturn(true);
        when(mModuleRegistry.getModuleListShownInSettings(any())).thenReturn(List.of(SINGLE_TAB));
        NtpCardsCoordinator coordinator =
                new NtpCardsCoordinator(
                        mContext,
                        mBottomSheetDelegate,
                        ObservableSuppliers.createNonNull(mProfile),
                        mModuleRegistry);

        View view = coordinator.getViewForTesting();
        MaterialSwitchWithText allCardsSwitch = view.findViewById(R.id.cards_switch_button);
        assertTrue(allCardsSwitch.isEnabled());
        assertTrue(allCardsSwitch.isChecked());
        ViewGroup ntpCardsList = view.findViewById(R.id.ntp_cards_container);
        MaterialSwitchWithText singleTabSwitch =
                (MaterialSwitchWithText) ntpCardsList.getChildAt(0);
        assertTrue(singleTabSwitch.isEnabled());
        assertTrue(singleTabSwitch.isChecked());
        // Showing the user's prefs doesn't write them back.
        verify(mHomeModulesConfigManager, never()).setPrefAllCardsEnabled(anyBoolean());
    }

    @Test
    public void testCardsDisabledByPolicy() {
        testCardsManagedByPolicyImpl(/* areCardsEnabledByPolicy= */ false);
    }

    @Test
    public void testCardsEnabledByPolicy() {
        testCardsManagedByPolicyImpl(/* areCardsEnabledByPolicy= */ true);
    }

    private void testCardsManagedByPolicyImpl(boolean areCardsEnabledByPolicy) {
        when(mPrefService.isManagedPreference(Pref.NTP_MODULES_VISIBLE)).thenReturn(true);
        when(mPrefService.getBoolean(Pref.NTP_MODULES_VISIBLE)).thenReturn(areCardsEnabledByPolicy);
        // The user's own prefs are the opposite of the policy value.
        when(mHomeModulesConfigManager.getPrefAllCardsEnabled())
                .thenReturn(!areCardsEnabledByPolicy);
        when(mHomeModulesConfigManager.getPrefModuleTypeEnabled(SINGLE_TAB))
                .thenReturn(!areCardsEnabledByPolicy);
        when(mModuleRegistry.getModuleListShownInSettings(any())).thenReturn(List.of(SINGLE_TAB));
        NtpCardsCoordinator coordinator =
                new NtpCardsCoordinator(
                        mContext,
                        mBottomSheetDelegate,
                        ObservableSuppliers.createNonNull(mProfile),
                        mModuleRegistry);

        // All switches show the policy value and are greyed out.
        View view = coordinator.getViewForTesting();
        MaterialSwitchWithText allCardsSwitch = view.findViewById(R.id.cards_switch_button);
        assertFalse(allCardsSwitch.isEnabled());
        assertEquals(areCardsEnabledByPolicy, allCardsSwitch.isChecked());
        ViewGroup ntpCardsList = view.findViewById(R.id.ntp_cards_container);
        MaterialSwitchWithText singleTabSwitch =
                (MaterialSwitchWithText) ntpCardsList.getChildAt(0);
        assertFalse(singleTabSwitch.isEnabled());
        assertEquals(areCardsEnabledByPolicy, singleTabSwitch.isChecked());
        assertEquals(
                View.VISIBLE,
                view.findViewById(R.id.cards_managed_disclaimer_text).getVisibility());
        // The user's own prefs aren't changed.
        verify(mHomeModulesConfigManager, never()).setPrefAllCardsEnabled(anyBoolean());
        verify(mHomeModulesConfigManager, never()).setPrefModuleTypeEnabled(anyInt(), anyBoolean());
    }
}
