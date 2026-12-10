// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.glic;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.FeatureOverrides;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicContextMenuUtils.LinkMenuPosition;
import org.chromium.chrome.browser.profiles.Profile;

/** Unit tests for {@link GlicContextMenuUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures({
    ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU,
    ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL,
    ChromeFeatureList.TAB_BOTTOM_SHEET,
})
public class GlicContextMenuUtilsUnitTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfileMock;
    @Mock private Profile mIncognitoProfileMock;
    @Mock private GlicEnabling.Natives mGlicEnablingJniMock;

    private Context mContext;

    @Before
    public void setUp() {
        mContext = ContextUtils.getApplicationContext();
        DeviceInfo.setIsDesktopForTesting(true);
        GlicEnablingJni.setInstanceForTesting(mGlicEnablingJniMock);

        when(mProfileMock.isOffTheRecord()).thenReturn(false);
        when(mIncognitoProfileMock.isOffTheRecord()).thenReturn(true);
        when(mGlicEnablingJniMock.isReadyForProfile(mProfileMock)).thenReturn(true);
        when(mGlicEnablingJniMock.isReadyForProfile(mIncognitoProfileMock)).thenReturn(false);
        when(mGlicEnablingJniMock.isShareImageEnabledForProfile(mProfileMock)).thenReturn(true);
        when(mGlicEnablingJniMock.isShareImageEnabledForProfile(mIncognitoProfileMock))
                .thenReturn(false);
    }

    @Test
    public void testIsGlicContextMenuEligible() {
        assertTrue(GlicContextMenuUtils.isGlicContextMenuEligible(mProfileMock));

        when(mGlicEnablingJniMock.isReadyForProfile(mProfileMock)).thenReturn(false);
        assertFalse(GlicContextMenuUtils.isGlicContextMenuEligible(mProfileMock));

        assertFalse(GlicContextMenuUtils.isGlicContextMenuEligible(null));
        assertFalse(GlicContextMenuUtils.isGlicContextMenuEligible(mIncognitoProfileMock));

        when(mGlicEnablingJniMock.isReadyForProfile(mProfileMock)).thenReturn(true);
        DeviceInfo.setIsAutomotiveForTesting(true);
        assertFalse(GlicContextMenuUtils.isGlicContextMenuEligible(mProfileMock));
    }

    @Test
    public void testShouldShowAskGeminiForLink_readyProfile() {
        assertTrue(GlicContextMenuUtils.shouldShowAskGeminiForLink(mProfileMock, mContext));
    }

    @Test
    public void testShouldShowAskGeminiForLink_signedOutOrIneligible() {
        when(mGlicEnablingJniMock.isReadyForProfile(mProfileMock)).thenReturn(false);
        assertFalse(GlicContextMenuUtils.shouldShowAskGeminiForLink(mProfileMock, mContext));
    }

    @Test
    public void testShouldShowAskGeminiForLink_nullOrIncognitoProfile() {
        assertFalse(GlicContextMenuUtils.shouldShowAskGeminiForLink(null, mContext));
        assertFalse(
                GlicContextMenuUtils.shouldShowAskGeminiForLink(mIncognitoProfileMock, mContext));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU)
    public void testShouldShowAskGeminiForLink_featureDisabled() {
        assertFalse(GlicContextMenuUtils.shouldShowAskGeminiForLink(mProfileMock, mContext));
    }

    @Test
    public void testShouldShowAskGeminiForSelection_readyProfile() {
        assertTrue(GlicContextMenuUtils.shouldShowAskGeminiForSelection(mProfileMock, mContext));
    }

    @Test
    public void testShouldShowAskGeminiForSelection_signedOutOrIneligible() {
        when(mGlicEnablingJniMock.isReadyForProfile(mProfileMock)).thenReturn(false);
        assertFalse(GlicContextMenuUtils.shouldShowAskGeminiForSelection(mProfileMock, mContext));
    }

    @Test
    public void testShouldShowAskGeminiForSelection_nullOrIncognitoProfile() {
        assertFalse(GlicContextMenuUtils.shouldShowAskGeminiForSelection(null, mContext));
        assertFalse(
                GlicContextMenuUtils.shouldShowAskGeminiForSelection(
                        mIncognitoProfileMock, mContext));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_on_page/true")
    public void testShouldShowAskGeminiForPage_readyProfile() {
        assertTrue(GlicContextMenuUtils.shouldShowAskGeminiForPage(mProfileMock, mContext));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_on_page/true")
    public void testShouldShowAskGeminiForPage_signedOutOrIneligible() {
        when(mGlicEnablingJniMock.isReadyForProfile(mProfileMock)).thenReturn(false);
        assertFalse(GlicContextMenuUtils.shouldShowAskGeminiForPage(mProfileMock, mContext));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_on_image_mobile/true")
    public void testShouldShowAskGeminiForImage_readyProfile() {
        assertTrue(GlicContextMenuUtils.shouldShowAskGeminiForImage(mProfileMock));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_on_image_mobile/true")
    public void testShouldShowAskGeminiForImage_signedOutOrIneligible() {
        when(mGlicEnablingJniMock.isReadyForProfile(mProfileMock)).thenReturn(false);
        assertFalse(GlicContextMenuUtils.shouldShowAskGeminiForImage(mProfileMock));
    }

    @Test
    public void testShouldShowGeminiOnTabStrip_readyProfile() {
        assertTrue(GlicContextMenuUtils.shouldShowGeminiOnTabStrip(mProfileMock));
    }

    @Test
    public void testShouldShowGeminiOnTabStrip_signedOutOrIneligible() {
        when(mGlicEnablingJniMock.isReadyForProfile(mProfileMock)).thenReturn(false);
        assertFalse(GlicContextMenuUtils.shouldShowGeminiOnTabStrip(mProfileMock));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_gemini_on_tab_strip/false")
    public void testShouldShowGeminiOnTabStrip_paramDisabled() {
        assertFalse(GlicContextMenuUtils.shouldShowGeminiOnTabStrip(mProfileMock));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":link_menu_position/after_copy")
    public void testGetAskGeminiLinkMenuPosition_afterCopy() {
        assertEquals(
                LinkMenuPosition.AFTER_COPY, GlicContextMenuUtils.getAskGeminiLinkMenuPosition());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":link_menu_position/bottom")
    public void testGetAskGeminiLinkMenuPosition_bottom() {
        assertEquals(LinkMenuPosition.BOTTOM, GlicContextMenuUtils.getAskGeminiLinkMenuPosition());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":link_menu_position/unknown")
    public void testGetAskGeminiLinkMenuPosition_unknownFallsBackToDefault() {
        assertEquals(LinkMenuPosition.DEFAULT, GlicContextMenuUtils.getAskGeminiLinkMenuPosition());
    }

    @Test
    public void testIneligibleProfile_doesNotQueryContextMenuFlag() {
        setOnlyPrerequisiteFlags(/* tabBottomSheet= */ true);
        GlicUtils.setIsSidePanelFormFactorForTesting(true);
        when(mGlicEnablingJniMock.isReadyForProfile(mProfileMock)).thenReturn(false);

        assertFalse(GlicContextMenuUtils.shouldShowAskGeminiForSelection(mProfileMock, mContext));
        assertFalse(GlicContextMenuUtils.shouldShowAskGeminiForLink(mProfileMock, mContext));
        assertFalse(GlicContextMenuUtils.shouldShowAskGeminiForPage(mProfileMock, mContext));
        assertFalse(GlicContextMenuUtils.shouldShowAskGeminiForImage(mProfileMock));
        assertFalse(GlicContextMenuUtils.shouldShowGeminiOnTabStrip(mProfileMock));
        verify(mGlicEnablingJniMock, never()).isShareImageEnabledForProfile(any());
    }

    @Test
    public void testContainerUnavailable_doesNotQueryContextMenuFlag() {
        setOnlyPrerequisiteFlags(/* tabBottomSheet= */ false);
        GlicUtils.setIsSidePanelFormFactorForTesting(false);

        assertFalse(GlicContextMenuUtils.shouldShowAskGeminiForSelection(mProfileMock, mContext));
        assertFalse(GlicContextMenuUtils.shouldShowAskGeminiForLink(mProfileMock, mContext));
        assertFalse(GlicContextMenuUtils.shouldShowAskGeminiForPage(mProfileMock, mContext));
        assertFalse(GlicContextMenuUtils.shouldShowAskGeminiForImage(mProfileMock));
        verify(mGlicEnablingJniMock, never()).isShareImageEnabledForProfile(any());
    }

    @Test
    public void testShareImageDisabled_doesNotQueryContextMenuFlag() {
        setOnlyPrerequisiteFlags(/* tabBottomSheet= */ true);
        when(mGlicEnablingJniMock.isShareImageEnabledForProfile(mProfileMock)).thenReturn(false);

        assertFalse(GlicContextMenuUtils.shouldShowAskGeminiForImage(mProfileMock));
    }

    /** Clears all other flag values, so that querying ClankGlicContextMenu throws. */
    private static void setOnlyPrerequisiteFlags(boolean tabBottomSheet) {
        FeatureOverrides.removeAllIncludingAnnotations();
        FeatureOverrides.newBuilder()
                .flag(ChromeFeatureList.TAB_BOTTOM_SHEET, tabBottomSheet)
                .apply();
    }
}
