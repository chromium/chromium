// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.safety_hub;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.magic_stack.HomeModulesConfigManager;
import org.chromium.chrome.browser.magic_stack.ModuleDelegate;
import org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType;
import org.chromium.chrome.browser.magic_stack.ModuleProvider;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefChangeRegistrarJni;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.modaldialog.ModalDialogManager;

/** Unit tests for {@link SafetyHubMagicStackBuilder}. */
@RunWith(BaseRobolectricTestRunner.class)
// Makes HomeModulesConfigManager per profile, so that the tests check the setting of the activity's
// original profile.
@EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
public class SafetyHubMagicStackBuilderTest {
    private static final String STARTUP_STATE_HISTOGRAM =
            "Settings.SafetyHub.MagicStack.StateOnStartup";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile;
    @Mock private ProfileProvider mProfileProvider;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private ModuleDelegate mModuleDelegate;
    @Mock private Callback<ModuleProvider> mBuildCallback;
    @Mock private PrefService mPrefService;
    @Mock private PrefChangeRegistrar.Natives mPrefChangeRegistrarJniMock;

    private final OneshotSupplierImpl<ProfileProvider> mProfileProviderSupplier =
            new OneshotSupplierImpl<>();

    @Before
    public void setUp() {
        ProfileManager.resetForTesting();
        HomeModulesConfigManager.resetProfileMapAfterTestForTesting();
        when(mProfileProvider.getOriginalProfile()).thenReturn(mProfile);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
    }

    @After
    public void tearDown() {
        ProfileManager.resetForTesting();
    }

    @Test
    public void testIsEligible() {
        testIsEligibleImpl(/* isAutomotive= */ false);
    }

    @Test
    public void testIsNotEligibleOnAutomotive() {
        testIsEligibleImpl(/* isAutomotive= */ true);
    }

    @Test
    public void testBuild_UsesModuleDelegateProfile() {
        UserPrefs.setPrefServiceForTesting(mProfile, mPrefService);
        PrefChangeRegistrarJni.setInstanceForTesting(mPrefChangeRegistrarJniMock);
        when(mModuleDelegate.getProfile()).thenReturn(mProfile);
        // The ProfileProvider supplier is never set, so build() must get the profile from the
        // ModuleDelegate.
        SafetyHubMagicStackBuilder builder = createBuilder();

        assertTrue(builder.build(mModuleDelegate, mBuildCallback));
        verify(mBuildCallback).onResult(any(SafetyHubMagicStackCoordinator.class));
        verify(mModuleDelegate).getProfile();
    }

    @Test
    public void testRecordsStartupStateOnceProfileIsAvailable() {
        testRecordsStartupStateImpl(/* isProfileAvailableFirst= */ false);
    }

    @Test
    public void testRecordsStartupStateWhenProfileIsAlreadyAvailable() {
        testRecordsStartupStateImpl(/* isProfileAvailableFirst= */ true);
    }

    private void testRecordsStartupStateImpl(boolean isProfileAvailableFirst) {
        if (!isProfileAvailableFirst) {
            // As on a cold start, where the builder is created before native is initialized.
            HistogramWatcher noRecordsWatcher =
                    HistogramWatcher.newBuilder().expectNoRecords(STARTUP_STATE_HISTOGRAM).build();
            createBuilder();
            ShadowLooper.idleMainLooper();
            noRecordsWatcher.assertExpected();
        }
        ProfileManager.onProfileAdded(mProfile);
        HomeModulesConfigManager.getForProfile(mProfile)
                .setPrefModuleTypeEnabled(ModuleType.SAFETY_HUB, false);
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(STARTUP_STATE_HISTOGRAM, false);

        mProfileProviderSupplier.set(mProfileProvider);
        if (isProfileAvailableFirst) {
            // As when the activity is recreated after native is initialized.
            createBuilder();
        }
        ShadowLooper.idleMainLooper();

        histogramWatcher.assertExpected();
    }

    private void testIsEligibleImpl(boolean isAutomotive) {
        DeviceInfo.setIsAutomotiveForTesting(isAutomotive);
        SafetyHubMagicStackBuilder builder = createBuilder();

        assertEquals(!isAutomotive, builder.isEligible(mProfile));
    }

    private SafetyHubMagicStackBuilder createBuilder() {
        Context context = RuntimeEnvironment.getApplication();
        return new SafetyHubMagicStackBuilder(
                context, mProfileProviderSupplier, mTabModelSelector, () -> mModalDialogManager);
    }
}
