// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.native_page;

import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.ui.native_page.NativePageTest.INVALID_URLS;
import static org.chromium.chrome.browser.ui.native_page.NativePageTest.VALID_URLS;
import static org.chromium.chrome.browser.ui.native_page.NativePageTest.isValidInIncognito;

import android.app.Activity;
import android.view.View;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManager;
import org.chromium.chrome.browser.native_page.NativePageFactory.TabShim;
import org.chromium.chrome.browser.pdf.PdfInfo;
import org.chromium.chrome.browser.pdf.PdfPage;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.ui.native_page.NativePage;
import org.chromium.chrome.browser.ui.native_page.NativePage.NativePageType;
import org.chromium.chrome.browser.ui.native_page.NativePageTest.UrlCombo;
import org.chromium.chrome.browser.url_constants.ExtensionsUrlOverrideRegistry;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.ui.webui.WebUiBuildflags;
import org.chromium.url.JUnitTestOrigins;
import org.chromium.url.Origin;

/** Tests public methods in NativePageFactory. */
@RunWith(BaseRobolectricTestRunner.class)
public class NativePageFactoryTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private PdfPage mPdfPage;
    @Mock private NativePage mCandidatePage;
    @Mock private Tab mTab;
    @Mock private BrowserControlsManager mBrowserControlsManager;
    @Mock private TabModelSelector mTabModelSelector;
    private Activity mActivity;
    private NativePageFactory mNativePageFactory;
    private PdfInfo mPdfInfo;
    private static final String PDF_LINK = "https://www.foo.com/testfiles/pdf/sample.pdf";

    private static class MockNativePage implements NativePage {
        public final @NativePageType int type;
        public int updateForUrlCalls;

        public MockNativePage(@NativePageType int type) {
            this.type = type;
        }

        @Override
        public void updateForUrl(String url) {
            updateForUrlCalls++;
        }

        @Override
        public String getUrl() {
            return null;
        }

        @Override
        public String getHost() {
            switch (type) {
                case NativePageType.NTP:
                    return UrlConstants.NTP_HOST;
                case NativePageType.BOOKMARKS:
                    return UrlConstants.BOOKMARKS_HOST;
                case NativePageType.RECENT_TABS:
                    return UrlConstants.RECENT_TABS_HOST;
                case NativePageType.HISTORY:
                    return UrlConstants.HISTORY_HOST;
                case NativePageType.SETTINGS:
                    return UrlConstants.SETTINGS_HOST;
                default:
                    Assert.fail("Unexpected NativePageType: " + type);
                    return null;
            }
        }

        @Override
        public void destroy() {}

        @Override
        public String getTitle() {
            return null;
        }

        @Override
        public int getBackgroundColor() {
            return 0;
        }

        @Override
        public boolean needsToolbarShadow() {
            return true;
        }

        @Override
        public View getView() {
            return null;
        }
    }

    private static class MockNativePageBuilder extends NativePageFactory.NativePageBuilder {
        private MockNativePageBuilder() {
            super(
                    null, null, null, null, null, null, null, null, null, null, null, null, null,
                    null, null, null, null, null, null, null, null, null);
        }

        @Override
        public NativePage buildNewTabPage(Tab tab, String url) {
            return new MockNativePage(NativePageType.NTP);
        }

        @Override
        public NativePage buildBookmarksPage(Tab tab) {
            return new MockNativePage(NativePageType.BOOKMARKS);
        }

        @Override
        public NativePage buildRecentTabsPage(Tab tab, String url) {
            return new MockNativePage(NativePageType.RECENT_TABS);
        }

        @Override
        public NativePage buildHistoryPage(Tab tab, String url) {
            return new MockNativePage(NativePageType.HISTORY);
        }

        @Override
        public NativePage buildSettingsPage(Tab tab, String url) {
            return new MockNativePage(NativePageType.SETTINGS);
        }
    }

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).get();
        mNativePageFactory =
                new NativePageFactory(
                        null, null, null, null, null, null, null, null, null, null, null, null,
                        null, null, null, null, null, null, null, null, null);
        mNativePageFactory.setNativePageBuilderForTesting(new MockNativePageBuilder());
        NativePageFactory.setPdfPageForTesting(mPdfPage);
        mPdfInfo = new PdfInfo();
        doReturn(PDF_LINK).when(mCandidatePage).getUrl();
    }

    /**
     * Ensures that NativePageFactory.createNativePageForURL() returns a native page of the right
     * type and reuses the candidate page if it's the right type.
     */
    @Test
    public void testCreateNativePage() {
        @NativePageType
        int[] candidateTypes =
                new int[] {
                    NativePageType.NONE,
                    NativePageType.NTP,
                    NativePageType.BOOKMARKS,
                    NativePageType.RECENT_TABS,
                    NativePageType.HISTORY
                };
        for (boolean isIncognito : new boolean[] {true, false}) {
            for (UrlCombo urlCombo : VALID_URLS) {
                if (isIncognito && !isValidInIncognito(urlCombo)) continue;
                for (@NativePageType int candidateType : candidateTypes) {
                    MockNativePage candidate =
                            candidateType == NativePageType.NONE
                                    ? null
                                    : new MockNativePage(candidateType);
                    MockNativePage page =
                            (MockNativePage)
                                    mNativePageFactory.createNativePageForURL(
                                            urlCombo.url, candidate, null, isIncognito, null);
                    String debugMessage =
                            String.format(
                                    "Failed test case: isIncognito=%s, urlCombo={%s,%s},"
                                            + " candidateType=%s",
                                    isIncognito,
                                    urlCombo.url,
                                    urlCombo.expectedType,
                                    candidateType);
                    Assert.assertNotNull(debugMessage, page);
                    Assert.assertEquals(debugMessage, 1, page.updateForUrlCalls);
                    Assert.assertEquals(debugMessage, urlCombo.expectedType, page.type);
                    if (candidateType == urlCombo.expectedType) {
                        Assert.assertSame(debugMessage, candidate, page);
                    } else {
                        Assert.assertNotSame(debugMessage, candidate, page);
                    }
                }
            }
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB)
    @Config(qualifiers = "sw600dp")
    public void testCreateSettingsPage() {
        MockNativePage page =
                (MockNativePage)
                        mNativePageFactory.createNativePageForURL(
                                UrlConstants.SETTINGS_URL, null, mTab, false, null);
        Assert.assertNotNull(page);
        Assert.assertEquals(NativePageType.SETTINGS, page.type);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB)
    @Config(qualifiers = "sw320dp")
    public void testCreateSettingsPageOnPhone() {
        MockNativePage page =
                (MockNativePage)
                        mNativePageFactory.createNativePageForURL(
                                UrlConstants.SETTINGS_URL, null, mTab, false, null);
        Assert.assertNotNull(page);
        Assert.assertEquals(NativePageType.SETTINGS, page.type);
    }

    @Test
    @DisableFeatures({ChromeFeatureList.SETTINGS_IN_TAB, ChromeFeatureList.SETTINGS_IN_TAB_DESKTOP})
    @Config(qualifiers = "sw600dp")
    public void testCreateSettingsPage_SettingsInTabDisabled() {
        MockNativePage page =
                (MockNativePage)
                        mNativePageFactory.createNativePageForURL(
                                UrlConstants.SETTINGS_URL, null, mTab, false, null);
        Assert.assertNull(page);
    }

    /**
     * Ensures that NativePageFactory.createNativePageForURL() returns null for URLs that don't
     * correspond to a native page.
     */
    @Test
    public void testCreateNativePageWithInvalidUrl() {
        for (UrlCombo urlCombo : VALID_URLS) {
            if (!isValidInIncognito(urlCombo)) {
                Assert.assertNull(
                        urlCombo.url,
                        mNativePageFactory.createNativePageForURL(
                                urlCombo.url, null, null, true, null));
            }
        }
        for (boolean isIncognito : new boolean[] {true, false}) {
            for (String invalidUrl : INVALID_URLS) {
                Assert.assertNull(
                        invalidUrl,
                        mNativePageFactory.createNativePageForURL(
                                invalidUrl, null, null, isIncognito, null));
            }
        }
    }

    @Test
    public void testCreateNativePageForCustomTab() {
        NativePage page =
                NativePageFactory.createNativePageForCustomTab(
                        PDF_LINK,
                        mCandidatePage,
                        mTab,
                        /* pdfInfo= */ null,
                        mBrowserControlsManager,
                        mTabModelSelector,
                        mActivity);
        Assert.assertNull("Only pdf native page is supported on custom tab.", page);

        Origin initiatorOrigin = JUnitTestOrigins.createTuple("https", "initiator.example", 443);
        PdfInfo pdfInfoWithInitiator = PdfInfo.initReuse(/* preferReuse= */ false, initiatorOrigin);
        page =
                NativePageFactory.createNativePageForCustomTab(
                        PDF_LINK,
                        mCandidatePage,
                        mTab,
                        pdfInfoWithInitiator,
                        mBrowserControlsManager,
                        mTabModelSelector,
                        mActivity);
        Assert.assertEquals(
                "Candidate page should be reused when the url matches.", mCandidatePage, page);
        verify(mCandidatePage).setInitiatorOrigin(initiatorOrigin);

        page =
                NativePageFactory.createNativePageForCustomTab(
                        PDF_LINK,
                        /* candidatePage= */ null,
                        mTab,
                        mPdfInfo,
                        mBrowserControlsManager,
                        mTabModelSelector,
                        mActivity);
        Assert.assertEquals("A new pdf page should be created.", mPdfPage, page);
    }

    @Test
    public void testCreateNativePageForURL_ReusedPdfUpdatesInitiatorOrigin() {
        Origin initiatorOrigin = JUnitTestOrigins.createTuple("https", "initiator.example", 443);
        PdfInfo pdfInfoWithInitiator = PdfInfo.initReuse(/* preferReuse= */ true, initiatorOrigin);
        doReturn(true).when(mCandidatePage).isPdf();
        doReturn(true)
                .when(mCandidatePage)
                .shouldReusePage(PDF_LINK, PDF_LINK, /* preferReuse= */ true);

        NativePage page =
                mNativePageFactory.createNativePageForURL(
                        PDF_LINK,
                        mCandidatePage,
                        mTab,
                        /* isIncognito= */ false,
                        pdfInfoWithInitiator);
        Assert.assertSame(mCandidatePage, page);
        verify(mCandidatePage).setInitiatorOrigin(initiatorOrigin);
    }

    @Test
    public void testCreateNativePageForCustomTab_doesNotReuseFrozenCandidate() {
        doReturn(true).when(mCandidatePage).isFrozen();

        NativePage page =
                NativePageFactory.createNativePageForCustomTab(
                        PDF_LINK,
                        mCandidatePage,
                        mTab,
                        mPdfInfo,
                        mBrowserControlsManager,
                        mTabModelSelector,
                        mActivity);

        // crbug.com/568278676: a frozen page has no view and must never be handed back.
        Assert.assertEquals(
                "A frozen candidate page must not be reused even when the url matches.",
                mPdfPage,
                page);
        verify(mCandidatePage, never()).updateForUrl(PDF_LINK);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CHROME_NATIVE_URL_OVERRIDING)
    public void testExtensionUrlOverrides() {
        // Test NTP override
        String ntpUrl = "chrome://newtab";
        Assert.assertNotNull(
                "NTP should be a native page by default.",
                mNativePageFactory.createNativePageForURL(ntpUrl, null, mTab, false, null));
        ExtensionsUrlOverrideRegistry.setNtpOverrideEnabled(true);
        Assert.assertNull(
                "NTP should not be a native page when overridden.",
                mNativePageFactory.createNativePageForURL(ntpUrl, null, mTab, false, null));
        Assert.assertNotNull(
                "Incognito NTP should still be a native page when NTP is overridden.",
                mNativePageFactory.createNativePageForURL(ntpUrl, null, mTab, true, null));
        ExtensionsUrlOverrideRegistry.setNtpOverrideEnabled(false);

        // Test incognito NTP override
        Assert.assertNotNull(
                "Incognito NTP should be a native page by default.",
                mNativePageFactory.createNativePageForURL(ntpUrl, null, mTab, true, null));
        ExtensionsUrlOverrideRegistry.setIncognitoNtpOverrideEnabled(true);
        Assert.assertNotNull(
                "NTP should still be a native page when incognito NTP is overridden.",
                mNativePageFactory.createNativePageForURL(ntpUrl, null, mTab, false, null));
        Assert.assertNull(
                "Incognito NTP should not be a native page when overridden.",
                mNativePageFactory.createNativePageForURL(ntpUrl, null, mTab, true, null));
        ExtensionsUrlOverrideRegistry.setIncognitoNtpOverrideEnabled(false);

        // Test Bookmarks override
        String bookmarksUrl = "chrome://bookmarks";
        Assert.assertNotNull(
                "Bookmarks should be a native page by default.",
                mNativePageFactory.createNativePageForURL(bookmarksUrl, null, mTab, false, null));
        ExtensionsUrlOverrideRegistry.setBookmarksPageOverrideEnabled(true);
        Assert.assertNull(
                "Bookmarks should not be a native page when overridden.",
                mNativePageFactory.createNativePageForURL(bookmarksUrl, null, mTab, false, null));
        Assert.assertNotNull(
                "Incognito Bookmarks should still be a native page when Bookmarks is overridden.",
                mNativePageFactory.createNativePageForURL(bookmarksUrl, null, mTab, true, null));
        ExtensionsUrlOverrideRegistry.setBookmarksPageOverrideEnabled(false);

        // Test incognito Bookmarks override
        Assert.assertNotNull(
                "Incognito Bookmarks should be a native page by default.",
                mNativePageFactory.createNativePageForURL(bookmarksUrl, null, mTab, true, null));
        ExtensionsUrlOverrideRegistry.setIncognitoBookmarksPageOverrideEnabled(true);
        Assert.assertNotNull(
                "Bookmarks should still be a native page when incognito Bookmarks is overridden.",
                mNativePageFactory.createNativePageForURL(bookmarksUrl, null, mTab, false, null));
        Assert.assertNull(
                "Incognito Bookmarks should not be a native page when overridden.",
                mNativePageFactory.createNativePageForURL(bookmarksUrl, null, mTab, true, null));
        ExtensionsUrlOverrideRegistry.setIncognitoBookmarksPageOverrideEnabled(false);

        // Test History override
        String historyUrl = "chrome://history";
        Assert.assertNotNull(
                "History should be a native page by default.",
                mNativePageFactory.createNativePageForURL(historyUrl, null, mTab, false, null));
        ExtensionsUrlOverrideRegistry.setHistoryPageOverrideEnabled(true);
        Assert.assertNull(
                "History should not be a native page when overridden.",
                mNativePageFactory.createNativePageForURL(historyUrl, null, mTab, false, null));
        Assert.assertNotNull(
                "Incognito history should always be a native page.",
                mNativePageFactory.createNativePageForURL(historyUrl, null, mTab, true, null));
        ExtensionsUrlOverrideRegistry.setHistoryPageOverrideEnabled(false);
    }

    @Test
    public void testTabShim_SelectTab_AlreadyVisible() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        TabShim tabShim = new TabShim(mTab, mBrowserControlsManager, mTabModelSelector, null);

        tabShim.selectTab();

        verify(mTabModelSelector, never()).getModelForTabId(anyInt());
        verify(mTabModelSelector, never()).selectModel(anyBoolean());
    }

    @Test
    public void testTabShim_SelectTab_Closing() {
        when(mTab.isClosing()).thenReturn(true);
        TabShim tabShim = new TabShim(mTab, mBrowserControlsManager, mTabModelSelector, null);

        tabShim.selectTab();

        verify(mTabModelSelector, never()).getModelForTabId(anyInt());
        verify(mTabModelSelector, never()).selectModel(anyBoolean());
    }

    @Test
    public void testTabShim_SelectTab_Destroyed() {
        when(mTab.isDestroyed()).thenReturn(true);
        TabShim tabShim = new TabShim(mTab, mBrowserControlsManager, mTabModelSelector, null);

        tabShim.selectTab();

        verify(mTabModelSelector, never()).getModelForTabId(anyInt());
        verify(mTabModelSelector, never()).selectModel(anyBoolean());
    }

    @Test
    public void testTabShim_SelectTab_SwitchesTab() {
        int tabId = 123;
        when(mTab.getId()).thenReturn(tabId);
        when(mTabModelSelector.getCurrentTab()).thenReturn(mock(Tab.class));

        TabModel model = mock(TabModel.class);
        when(mTabModelSelector.getModelForTabId(tabId)).thenReturn(model);
        when(model.isIncognito()).thenReturn(false);
        when(model.getTabById(tabId)).thenReturn(mTab);
        when(model.indexOf(mTab)).thenReturn(2);

        TabShim tabShim = new TabShim(mTab, mBrowserControlsManager, mTabModelSelector, null);

        tabShim.selectTab();

        verify(mTabModelSelector).selectModel(false);
        verify(model).setIndex(2, TabSelectionType.FROM_USER);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.USE_WEB_UI_BOOKMARKS_ANDROID)
    public void testCreateNativePage_WebUiBookmarksEnabled() {
        for (String url :
                new String[] {
                    "chrome://bookmarks/",
                    "chrome-native://bookmarks/",
                    "chrome-native://bookmarks/folder/1",
                }) {
            MockNativePage page =
                    (MockNativePage)
                            mNativePageFactory.createNativePageForURL(url, null, mTab, false, null);
            if (WebUiBuildflags.ENABLE_WEBUI_BOOKMARKS) {
                Assert.assertNull("Expected WebUI page (null NativePage) for " + url, page);
            } else {
                Assert.assertNotNull(
                        "Expected native page when WebUI bookmarks buildflag is off for " + url,
                        page);
                Assert.assertEquals(NativePageType.BOOKMARKS, page.type);
                Assert.assertEquals(UrlConstants.BOOKMARKS_HOST, page.getHost());
            }
        }
    }
}
