// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.contextmenu;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.TriState;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.blink_public.common.ContextMenuDataMediaFlags;
import org.chromium.blink_public.common.ContextMenuDataMediaType;
import org.chromium.chrome.browser.contextmenu.ChromeContextMenuPopulator.ContextMenuMode;
import org.chromium.chrome.browser.download.DownloadUtils;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.TabContextMenuItemDelegate;
import org.chromium.components.embedder_support.contextmenu.ContextMenuNativeDelegate;
import org.chromium.components.embedder_support.contextmenu.ContextMenuParams;
import org.chromium.ui.listmenu.MenuModelBridge;
import org.chromium.ui.mojom.MenuSourceType;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.List;
import java.util.function.Predicate;

/** Robolectric unit tests for {@link ChromeContextMenuPopulator} Ask Gemini menu gating. */
@RunWith(BaseRobolectricTestRunner.class)
public class ChromeContextMenuPopulatorUnitTest {
    private static final GURL IMAGE_URL = new GURL("https://www.example.com/image.png");

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private TabContextMenuItemDelegate mItemDelegate;
    @Mock private ContextMenuNativeDelegate mNativeDelegate;
    @Mock private Profile mProfile;
    @Mock private MenuModelBridge mMenuModelBridge;

    @Before
    public void setUp() {
        DownloadUtils.setIsDownloadRestrictedByPolicyForTesting(TriState.FALSE);
        Profile.setProfileFromWebContentsForTesting(mProfile);
    }

    @After
    public void tearDown() {
        DownloadUtils.setIsDownloadRestrictedByPolicyForTesting(TriState.NOT_SET);
    }

    private ChromeContextMenuPopulator createPopulator(
            @ContextMenuMode int mode, ContextMenuParams params) {
        return new ChromeContextMenuPopulator(
                mItemDelegate,
                () -> null,
                List.of(),
                mode,
                ContextUtils.getApplicationContext(),
                params,
                mNativeDelegate);
    }

    private ContextMenuParams createParams(
            @ContextMenuDataMediaType int mediaType,
            GURL linkUrl,
            String linkText,
            GURL unfilteredLinkUrl,
            GURL srcUrl,
            String titleText) {
        return new ContextMenuParams(
                /* nativePtr= */ null,
                mMenuModelBridge,
                mediaType,
                ContextMenuDataMediaFlags.MEDIA_NONE,
                JUnitTestGURLs.EXAMPLE_URL,
                linkUrl,
                linkText,
                unfilteredLinkUrl,
                srcUrl,
                titleText,
                /* referrer= */ null,
                /* canSaveMedia= */ false,
                /* triggeringTouchXDp= */ 0,
                /* triggeringTouchYDp= */ 0,
                MenuSourceType.MOUSE,
                /* openedFromHighlight= */ false,
                /* openedFromInterestFor= */ false,
                /* additionalNavigationParams= */ null);
    }

    private ContextMenuParams createLinkParams() {
        return createParams(
                ContextMenuDataMediaType.NONE,
                JUnitTestGURLs.URL_1,
                /* linkText= */ "Link",
                JUnitTestGURLs.URL_1,
                GURL.emptyGURL(),
                /* titleText= */ "");
    }

    private ContextMenuParams createPageParams() {
        return createParams(
                ContextMenuDataMediaType.NONE,
                GURL.emptyGURL(),
                /* linkText= */ "",
                GURL.emptyGURL(),
                GURL.emptyGURL(),
                /* titleText= */ "");
    }

    private ContextMenuParams createImageParams() {
        return createParams(
                ContextMenuDataMediaType.IMAGE,
                GURL.emptyGURL(),
                /* linkText= */ "",
                GURL.emptyGURL(),
                IMAGE_URL,
                /* titleText= */ "Image");
    }

    private void assertHiddenOutsideNormalMode(
            ContextMenuParams params, Predicate<ChromeContextMenuPopulator> shouldShow) {
        assertFalse(shouldShow.test(createPopulator(ContextMenuMode.CUSTOM_TAB, params)));
        assertFalse(shouldShow.test(createPopulator(ContextMenuMode.WEB_APP, params)));
        assertFalse(shouldShow.test(createPopulator(ContextMenuMode.NETWORK_BOUND_TAB, params)));
        assertFalse(shouldShow.test(createPopulator(ContextMenuMode.THIN_WEB_VIEW, params)));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU, ChromeFeatureList.TAB_BOTTOM_SHEET})
    public void testShouldShowAskGeminiForLink_hiddenOutsideNormalMode() {
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = createLinkParams();

        assertTrue(createPopulator(ContextMenuMode.NORMAL, params).shouldShowAskGeminiForLink());
        assertHiddenOutsideNormalMode(
                params, ChromeContextMenuPopulator::shouldShowAskGeminiForLink);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_on_page/true",
        ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL,
    })
    public void testShouldShowAskGeminiForPage_hiddenOutsideNormalMode() {
        DeviceInfo.setIsDesktopForTesting(true);
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = createPageParams();

        assertTrue(createPopulator(ContextMenuMode.NORMAL, params).shouldShowAskGeminiForPage());
        assertHiddenOutsideNormalMode(
                params, ChromeContextMenuPopulator::shouldShowAskGeminiForPage);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_on_image_mobile/true",
        ChromeFeatureList.TAB_BOTTOM_SHEET,
    })
    public void testShouldShowAskGeminiForImage_hiddenOutsideNormalMode() {
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = createImageParams();

        assertTrue(createPopulator(ContextMenuMode.NORMAL, params).shouldShowAskGeminiForImage());
        assertHiddenOutsideNormalMode(
                params, ChromeContextMenuPopulator::shouldShowAskGeminiForImage);
    }
}
