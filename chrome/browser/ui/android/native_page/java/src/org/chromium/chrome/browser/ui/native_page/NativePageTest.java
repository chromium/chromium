// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.native_page;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;

import org.junit.After;
import org.junit.Assert;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.annotation.Config;

import org.chromium.base.DeviceInfo;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.download.DownloadFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.history.HistoryFeatures;
import org.chromium.chrome.browser.ui.native_page.NativePage.NativePageType;
import org.chromium.components.extensions.ExtensionsBuildflags;
import org.chromium.ui.webui.WebUiBuildflags;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestOrigins;
import org.chromium.url.Origin;

/** Tests public methods in NativePage. */
@RunWith(BaseRobolectricTestRunner.class)
public class NativePageTest {
    public static class UrlCombo {
        public String url;
        public @NativePageType int expectedType;

        public UrlCombo(String url, @NativePageType int expectedType) {
            this.url = url;
            this.expectedType = expectedType;
        }
    }

    public static final UrlCombo[] VALID_URLS = {
        new UrlCombo("chrome-native://newtab", NativePageType.NTP),
        new UrlCombo("chrome-native://newtab/", NativePageType.NTP),
        new UrlCombo("chrome-native://bookmarks", NativePageType.BOOKMARKS),
        new UrlCombo("chrome-native://bookmarks/", NativePageType.BOOKMARKS),
        new UrlCombo("chrome-native://bookmarks/#245", NativePageType.BOOKMARKS),
        new UrlCombo("chrome-native://recent-tabs", NativePageType.RECENT_TABS),
        new UrlCombo("chrome-native://recent-tabs/", NativePageType.RECENT_TABS),
        new UrlCombo("chrome://history/", NativePageType.HISTORY)
    };

    public static final String[] INVALID_URLS = {
        null,
        "",
        "newtab",
        "newtab@google.com:80",
        "/newtab",
        "://newtab",
        "chrome://",
        "chrome://most_visited",
        "chrome-native://",
        "chrome-native://newtablet",
        "chrome-native://bookmarks-inc",
        "chrome-native://recent_tabs",
        "chrome-native://recent-tabswitcher",
        "chrome-native://most_visited",
        "chrome-native://astronaut",
        "chrome-internal://newtab",
        "french-fries://newtab",
        "http://bookmarks",
        "https://recent-tabs",
        "newtab://recent-tabs",
        "recent-tabs bookmarks",
    };

    public static boolean isValidInIncognito(UrlCombo urlCombo) {
        return urlCombo.expectedType != NativePageType.RECENT_TABS;
    }

    @After
    public void tearDown() {
        DeviceInfo.resetIsDesktopForTesting();
    }

    /** Ensures that NativePage.isNativePageUrl() returns true for native page URLs. */
    @Test
    public void testPositiveIsNativePageUrl() {
        for (UrlCombo urlCombo : VALID_URLS) {
            String url = urlCombo.url;
            GURL gurl = new GURL(url);
            Assert.assertTrue(url, NativePage.isNativePageUrl(gurl, false, false));
            if (isValidInIncognito(urlCombo)) {
                Assert.assertTrue(url, NativePage.isNativePageUrl(gurl, true, false));
            }
        }
    }

    /**
     * Ensures that NativePage.isNativePageUrl() returns false for URLs that don't correspond to a
     * native page.
     */
    @Test
    public void testNegativeIsNativePageUrl() {
        for (String invalidUrl : INVALID_URLS) {
            GURL gurl = new GURL(invalidUrl);
            Assert.assertFalse(invalidUrl, NativePage.isNativePageUrl(gurl, false, false));
            Assert.assertFalse(invalidUrl, NativePage.isNativePageUrl(gurl, true, false));
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB)
    @Config(qualifiers = "sw600dp")
    public void testNativePageType_Settings() {
        String url = "chrome://settings";
        GURL gurl = new GURL(url);
        Assert.assertEquals(
                "Settings page should be a native page",
                NativePageType.SETTINGS,
                NativePage.nativePageType(gurl, null, false, false, false));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB)
    @Config(qualifiers = "sw600dp")
    public void testNativePageType_SettingsInIncognito() {
        String url = "chrome://settings";
        GURL gurl = new GURL(url);
        Assert.assertEquals(
                "Settings page should not exist in incognito",
                NativePageType.NONE,
                NativePage.nativePageType(gurl, null, /* isIncognito= */ true, false, false));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB)
    @Config(qualifiers = "sw320dp")
    public void testNativePageType_SettingsOnPhone() {
        String url = "chrome://settings";
        GURL gurl = new GURL(url);
        Assert.assertEquals(
                "Settings page should be a native page on phone",
                NativePageType.SETTINGS,
                NativePage.nativePageType(gurl, null, false, false, false));
    }

    @Test
    @DisableFeatures({ChromeFeatureList.SETTINGS_IN_TAB, ChromeFeatureList.SETTINGS_IN_TAB_DESKTOP})
    @Config(qualifiers = "sw600dp")
    public void testNativePageType_SettingsDisabled() {
        String url = "chrome://settings";
        GURL gurl = new GURL(url);
        Assert.assertEquals(
                "Settings page should not be a native page",
                NativePageType.NONE,
                NativePage.nativePageType(gurl, null, false, false, false));
    }

    @Test
    public void testNativePageType_Pdf() {
        String url1 = "chrome-native://pdf/link?url=xyz";
        String url2 = "chrome-native://pdf/link?url=abc";

        GURL gurl1 = new GURL(url1);

        NativePage candidatePage = mock(NativePage.class);
        final boolean incognito = true;
        final boolean urlTyped = true;
        final boolean loadPdf = true;
        doReturn(url1).when(candidatePage).getUrl();
        Assert.assertEquals(
                "Pdf page should be created for non-pdf -> pdf",
                NativePageType.PDF,
                NativePage.nativePageType(gurl1, candidatePage, !incognito, !urlTyped, loadPdf));

        doReturn(true).when(candidatePage).isPdf();
        doReturn(true).when(candidatePage).shouldReusePage(eq(url1), eq(url1), eq(!urlTyped));
        Assert.assertEquals(
                "Candidate page should be reused for pdf -> pdf",
                NativePageType.CANDIDATE,
                NativePage.nativePageType(gurl1, candidatePage, !incognito, !urlTyped, loadPdf));

        doReturn(false).when(candidatePage).shouldReusePage(eq(url1), eq(url1), eq(!urlTyped));
        Assert.assertEquals(
                "Pdf page should be created for pdf activity restart",
                NativePageType.PDF,
                NativePage.nativePageType(gurl1, candidatePage, !incognito, !urlTyped, loadPdf));

        doReturn(url2).when(candidatePage).getUrl();
        doReturn(true).when(candidatePage).shouldReusePage(eq(url2), eq(url1), eq(!urlTyped));
        Assert.assertEquals(
                "Candidate page should be reused for pdf pages",
                NativePageType.CANDIDATE,
                NativePage.nativePageType(gurl1, candidatePage, !incognito, !urlTyped, loadPdf));

        Assert.assertEquals(
                "Native page should not be created without associated pdf download",
                NativePageType.NONE,
                NativePage.nativePageType(gurl1, candidatePage, !incognito, !urlTyped, !loadPdf));
    }

    @Test
    public void testNativePageType_FrozenCandidateIsNeverReused() {
        // A frozen page has no view, so it must never be returned as CANDIDATE even when its URL or
        // host matches (crbug.com/568278676).
        NativePage candidatePage = mock(NativePage.class);
        doReturn(true).when(candidatePage).isFrozen();

        String pdfUrl = "chrome-native://pdf/link?url=xyz";
        doReturn(pdfUrl).when(candidatePage).getUrl();
        doReturn(true).when(candidatePage).isPdf();
        doReturn(true).when(candidatePage).shouldReusePage(any(), any(), anyBoolean());
        Assert.assertEquals(
                "Frozen pdf candidate should not be reused",
                NativePageType.PDF,
                NativePage.nativePageType(
                        new GURL(pdfUrl),
                        candidatePage,
                        /* isIncognito= */ false,
                        /* preferReuse= */ true,
                        /* hasPdfDownload= */ true));

        doReturn("newtab").when(candidatePage).getHost();
        Assert.assertEquals(
                "Frozen chrome-scheme candidate should not be reused",
                NativePageType.NTP,
                NativePage.nativePageType(
                        new GURL("chrome-native://newtab/"),
                        candidatePage,
                        /* isIncognito= */ false,
                        /* preferReuse= */ false,
                        /* hasPdfDownload= */ false));
    }

    @Test
    @DisableFeatures({
        ChromeFeatureList.CHROME_NATIVE_URL_OVERRIDING,
        ChromeFeatureList.MIGRATE_MANAGEMENT_TO_WEBUI_ON_MOBILE
    })
    public void testManagementPage_Mobile_FeatureDisabled() {
        if (ExtensionsBuildflags.ENABLE_EXTENSIONS_CORE) {
            return;
        }
        GURL url = new GURL("chrome://management");
        Assert.assertEquals(
                "Management page should be native on mobile when feature is disabled",
                NativePageType.MANAGEMENT,
                NativePage.nativePageType(url, null, false, false, false));
        Assert.assertTrue(
                "isNativePageUrl should be true on mobile when feature is disabled",
                NativePage.isNativePageUrl(url, false, false));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CHROME_NATIVE_URL_OVERRIDING)
    @EnableFeatures(ChromeFeatureList.MIGRATE_MANAGEMENT_TO_WEBUI_ON_MOBILE)
    public void testManagementPage_Mobile_FeatureEnabled() {
        if (ExtensionsBuildflags.ENABLE_EXTENSIONS_CORE) {
            return;
        }
        GURL url = new GURL("chrome://management");
        Assert.assertEquals(
                "Management page should be WebUI on mobile when feature is enabled",
                NativePageType.NONE,
                NativePage.nativePageType(url, null, false, false, false));
        Assert.assertFalse(
                "isNativePageUrl should be false on mobile when feature is enabled",
                NativePage.isNativePageUrl(url, false, false));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CHROME_NATIVE_URL_OVERRIDING)
    public void testManagementPage_Desktop() {
        GURL url = new GURL("chrome://management");
        Assert.assertEquals(
                "Management page should be WebUI on desktop",
                NativePageType.NONE,
                NativePage.nativePageType(url, null, false, false, false));
        Assert.assertFalse(
                "isNativePageUrl should be false on desktop",
                NativePage.isNativePageUrl(url, false, false));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_WEB_UI_DOWNLOADS)
    public void testNativePageType_Downloads_DesktopWebUiEnabled() {
        DeviceInfo.setIsDesktopForTesting(true);
        Assert.assertTrue(DownloadFeatures.isAndroidDesktopWebUiDownloadsEnabled());
        for (String spec : new String[] {"chrome://downloads/", "chrome-native://downloads/"}) {
            GURL url = new GURL(spec);
            for (boolean isIncognito : new boolean[] {false, true}) {
                Assert.assertEquals(
                        "Downloads page should be WebUI on desktop when feature is enabled: "
                                + spec,
                        NativePageType.NONE,
                        NativePage.nativePageType(
                                url,
                                /* candidatePage= */ null,
                                isIncognito,
                                /* preferReuse= */ false,
                                /* hasPdfDownload= */ false));
            }
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_WEB_UI_DOWNLOADS)
    public void testNativePageType_Downloads_DesktopWebUiDisabled_NonDesktop() {
        DeviceInfo.setIsDesktopForTesting(false);
        Assert.assertFalse(DownloadFeatures.isAndroidDesktopWebUiDownloadsEnabled());
        GURL url = new GURL("chrome://downloads/");
        Assert.assertEquals(
                "Downloads page should be native on non-desktop even when feature is enabled",
                NativePageType.DOWNLOADS,
                NativePage.nativePageType(
                        url,
                        /* candidatePage= */ null,
                        /* isIncognito= */ false,
                        /* preferReuse= */ false,
                        /* hasPdfDownload= */ false));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_DESKTOP_WEB_UI_DOWNLOADS)
    public void testNativePageType_Downloads_DesktopWebUiDisabled_FeatureDisabled() {
        DeviceInfo.setIsDesktopForTesting(true);
        Assert.assertFalse(DownloadFeatures.isAndroidDesktopWebUiDownloadsEnabled());
        GURL url = new GURL("chrome://downloads/");
        Assert.assertEquals(
                "Downloads page should be native when feature is disabled",
                NativePageType.DOWNLOADS,
                NativePage.nativePageType(
                        url,
                        /* candidatePage= */ null,
                        /* isIncognito= */ false,
                        /* preferReuse= */ false,
                        /* hasPdfDownload= */ false));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_WEB_UI_HISTORY)
    public void testNativePageType_History_DesktopWebUiEnabled() {
        DeviceInfo.setIsDesktopForTesting(true);
        Assert.assertTrue(HistoryFeatures.isAndroidDesktopWebUiHistoryEnabled());
        GURL url = new GURL("chrome://history/");
        Assert.assertEquals(
                "History page should be WebUI on desktop when feature is enabled",
                NativePageType.NONE,
                NativePage.nativePageType(
                        url,
                        /* candidatePage= */ null,
                        /* isIncognito= */ false,
                        /* preferReuse= */ false,
                        /* hasPdfDownload= */ false));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_WEB_UI_HISTORY)
    public void testNativePageType_History_DesktopWebUiDisabled_NonDesktop() {
        DeviceInfo.setIsDesktopForTesting(false);
        Assert.assertFalse(HistoryFeatures.isAndroidDesktopWebUiHistoryEnabled());
        GURL url = new GURL("chrome://history/");
        Assert.assertEquals(
                "History page should be native on non-desktop even when feature is enabled",
                NativePageType.HISTORY,
                NativePage.nativePageType(
                        url,
                        /* candidatePage= */ null,
                        /* isIncognito= */ false,
                        /* preferReuse= */ false,
                        /* hasPdfDownload= */ false));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_DESKTOP_WEB_UI_HISTORY)
    public void testNativePageType_History_DesktopWebUiDisabled_FeatureDisabled() {
        DeviceInfo.setIsDesktopForTesting(true);
        Assert.assertFalse(HistoryFeatures.isAndroidDesktopWebUiHistoryEnabled());
        GURL url = new GURL("chrome://history/");
        Assert.assertEquals(
                "History page should be native when feature is disabled",
                NativePageType.HISTORY,
                NativePage.nativePageType(
                        url,
                        /* candidatePage= */ null,
                        /* isIncognito= */ false,
                        /* preferReuse= */ false,
                        /* hasPdfDownload= */ false));
    }

    @Test
    public void testFrozenNativePage_PreservesInitiatorOrigin() {
        NativePage page = mock(NativePage.class);
        Origin initiatorOrigin = JUnitTestOrigins.createTuple("https", "initiator.example", 443);
        doReturn("pdf").when(page).getHost();
        doReturn("chrome-native://pdf/link?url=https%3A%2F%2Fexample.com%2Fdoc.pdf")
                .when(page)
                .getUrl();
        doReturn("doc.pdf").when(page).getTitle();
        doReturn(true).when(page).isPdf();
        doReturn(initiatorOrigin).when(page).getInitiatorOrigin();

        FrozenNativePage frozen = FrozenNativePage.freeze(page);
        Assert.assertEquals(initiatorOrigin, frozen.getInitiatorOrigin());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.USE_WEB_UI_BOOKMARKS_ANDROID)
    public void testBookmarksPage_WebUiEnabled() {
        @NativePageType
        int expectedType =
                WebUiBuildflags.ENABLE_WEBUI_BOOKMARKS
                        ? NativePageType.NONE
                        : NativePageType.BOOKMARKS;
        boolean expectedIsNative = !WebUiBuildflags.ENABLE_WEBUI_BOOKMARKS;
        for (String spec :
                new String[] {"chrome://bookmarks/", "chrome-native://bookmarks/folder/123"}) {
            GURL url = new GURL(spec);
            for (boolean isIncognito : new boolean[] {false, true}) {
                Assert.assertEquals(
                        "Unexpected nativePageType() for " + spec,
                        expectedType,
                        NativePage.nativePageType(
                                url,
                                /* candidatePage= */ null,
                                isIncognito,
                                /* preferReuse= */ false,
                                /* hasPdfDownload= */ false));
                Assert.assertEquals(
                        "Unexpected isNativePageUrl() for " + spec,
                        expectedIsNative,
                        NativePage.isNativePageUrl(url, isIncognito, /* hasPdfDownload= */ false));
            }
        }
    }

    @Test
    @DisableFeatures(ChromeFeatureList.USE_WEB_UI_BOOKMARKS_ANDROID)
    public void testBookmarksPage_WebUiDisabled_ReturnsNative() {
        for (String spec :
                new String[] {"chrome://bookmarks/", "chrome-native://bookmarks/folder/123"}) {
            GURL url = new GURL(spec);
            for (boolean isIncognito : new boolean[] {false, true}) {
                Assert.assertEquals(
                        "WebUI bookmarks disabled should route to native BookmarkPage: " + spec,
                        NativePageType.BOOKMARKS,
                        NativePage.nativePageType(
                                url,
                                /* candidatePage= */ null,
                                isIncognito,
                                /* preferReuse= */ false,
                                /* hasPdfDownload= */ false));
                Assert.assertTrue(
                        "isNativePageUrl() should be true with WebUI bookmarks disabled: " + spec,
                        NativePage.isNativePageUrl(url, isIncognito, /* hasPdfDownload= */ false));
            }
        }
    }
}
