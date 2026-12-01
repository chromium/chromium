// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.fusebox;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.when;

import android.content.Context;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.RuntimeEnvironment;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.components.omnibox.OmniboxFeatureList;

/** Unit tests for {@link FuseboxFeatureUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures({
    OmniboxFeatureList.OMNIBOX_FUSEBOX_USER_ED_GUIDED_TOUR,
    OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT
})
@NullMarked
public class FuseboxFeatureUtilsUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Profile mProfile;
    @Mock private ComposeboxQueryControllerBridge.Natives mComposeboxBridgeJni;

    private Context mContext;

    @Before
    public void setUp() {
        mContext = RuntimeEnvironment.getApplication();
        ComposeboxQueryControllerBridgeJni.setInstanceForTesting(mComposeboxBridgeJni);
    }

    @Test
    public void isFuseboxGuidedTourEligible_allRequirementsMet_returnsTrue() {
        when(mComposeboxBridgeJni.isFuseboxEligibleForProfile(mProfile)).thenReturn(true);

        assertTrue(FuseboxFeatureUtils.isFuseboxGuidedTourEligible(mContext, mProfile));
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_USER_ED_GUIDED_TOUR)
    public void isFuseboxGuidedTourEligible_guidedTourFlagDisabled_returnsFalse() {
        assertFalse(FuseboxFeatureUtils.isFuseboxGuidedTourEligible(mContext, mProfile));
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void isFuseboxGuidedTourEligible_multimodalInputDisabled_returnsFalse() {
        assertFalse(FuseboxFeatureUtils.isFuseboxGuidedTourEligible(mContext, mProfile));
    }

    @Test
    public void isFuseboxGuidedTourEligible_desktopPlatform_returnsFalse() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);

        assertFalse(FuseboxFeatureUtils.isFuseboxGuidedTourEligible(mContext, mProfile));
    }

    @Test
    public void isFuseboxGuidedTourEligible_nullProfile_returnsFalse() {
        assertFalse(FuseboxFeatureUtils.isFuseboxGuidedTourEligible(mContext, null));
    }

    @Test
    public void isFuseboxGuidedTourEligible_offTheRecordProfile_returnsFalse() {
        when(mProfile.isOffTheRecord()).thenReturn(true);

        assertFalse(FuseboxFeatureUtils.isFuseboxGuidedTourEligible(mContext, mProfile));
    }

    @Test
    public void isFuseboxGuidedTourEligible_profileNotFuseboxEligible_returnsFalse() {
        when(mComposeboxBridgeJni.isFuseboxEligibleForProfile(mProfile)).thenReturn(false);

        assertFalse(FuseboxFeatureUtils.isFuseboxGuidedTourEligible(mContext, mProfile));
    }
}
