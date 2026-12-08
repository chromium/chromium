// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.share.link_to_text;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.Callback;
import org.chromium.base.TriState;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.blink.mojom.TextFragmentReceiver;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.share.ChromeShareExtras;
import org.chromium.chrome.browser.share.share_sheet.ChromeOptionShareCallback;
import org.chromium.chrome.browser.share.share_sheet.ShareSheetLinkToggleCoordinator.LinkToggleState;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.browser_ui.share.ShareParams;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtils;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtilsJni;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

/** Tests for {@link LinkToTextCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.TEXT_HIGHLIGHT_FULL_LINK)
public class LinkToTextCoordinatorTest {

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private ChromeOptionShareCallback mShareCallback;
    @Mock private WindowAndroid mWindow;
    @Mock private Tab mTab;
    @Mock private WebContents mWebContents;
    @Mock private WebDistillerUrlUtils.Natives mDistillerUrlUtilsJniMock;
    @Mock private LinkToTextBridge.Natives mLinkToTextBridge;
    @Captor private ArgumentCaptor<Callback<GURL>> mCallbackCaptor;

    private LinkToTextCoordinator mLinkToTextCoordinator;
    private Activity mActivity;
    private ChromeShareExtras mChromeShareExtras;
    private ChromeShareExtras mReshareChromeShareExtras;
    private String mSelector;
    private Integer mError;
    private Integer mReadyStatus;
    private boolean mIsRemoteRequestResultSet;

    private static final String SELECTED_TEXT = "selection";
    private static final String VISIBLE_URL = JUnitTestGURLs.EXAMPLE_URL.getSpec();
    private static final String BLOCKLIST_URL = JUnitTestGURLs.URL_1.getSpec();
    private static final String SELECTED_TEXT_LONG =
            "This textbook has more freedom than most (but see some exceptions).";
    private static final long SHARE_START_TIME = 1L;

    private void checkShowsShareSheetWithNoLink() {
        ShareParams shareParams = mLinkToTextCoordinator.getShareParams(LinkToggleState.NO_LINK);
        verify(mShareCallback, times(1))
                .showShareSheet(eq(shareParams), any(), eq(SHARE_START_TIME));
        Assert.assertEquals("", shareParams.getUrl());
        Assert.assertEquals(TriState.FALSE, shareParams.getLinkToTextSuccessful());
    }

    private void checkShowsShareSheetWithLink(String url) {
        ShareParams shareParams = mLinkToTextCoordinator.getShareParams(LinkToggleState.LINK);
        verify(mShareCallback, times(1))
                .showShareSheet(eq(shareParams), any(), eq(SHARE_START_TIME));
        Assert.assertEquals(url, shareParams.getUrl());
        Assert.assertEquals(TriState.TRUE, shareParams.getLinkToTextSuccessful());
    }

    private void setGenerationRemoteRequestResults(
            String selector, Integer error, Integer readyStatus) {
        mIsRemoteRequestResultSet = true;
        mSelector = selector;
        mError = error;
        mReadyStatus = readyStatus;
    }

    private void setReshareRemoteRequestResults(String selector) {
        mIsRemoteRequestResultSet = true;
        mSelector = selector;
    }

    @Before
    public void setUpTest() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        WebDistillerUrlUtilsJni.setInstanceForTesting(mDistillerUrlUtilsJniMock);
        when(mDistillerUrlUtilsJniMock.getOriginalUrlFromDistillerUrl(any(String.class)))
                .thenAnswer(
                        (invocation) -> {
                            return new GURL((String) invocation.getArguments()[0]);
                        });
        doNothing().when(mShareCallback).showShareSheet(any(), any(), anyLong());
        RenderFrameHost defaultMainFrame = Mockito.mock(RenderFrameHost.class);
        when(defaultMainFrame.isOutermostMainFrame()).thenReturn(true);
        when(mWebContents.getMainFrame()).thenReturn(defaultMainFrame);
        when(mWebContents.getFocusedFrame()).thenReturn(defaultMainFrame);
        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mTab.getWindowAndroid()).thenReturn(mWindow);
        when(mTab.getContext()).thenReturn(mActivity);

        LinkToTextBridgeJni.setInstanceForTesting(mLinkToTextBridge);
        when(mLinkToTextBridge.shouldOfferLinkToText(any(GURL.class)))
                .thenAnswer(
                        (invocation) -> {
                            return !((GURL) invocation.getArguments()[0])
                                    .getSpec()
                                    .equals(BLOCKLIST_URL);
                        });
        mChromeShareExtras = new ChromeShareExtras.Builder().build();
        mReshareChromeShareExtras =
                new ChromeShareExtras.Builder().setIsReshareHighlightedText(true).build();

        mLinkToTextCoordinator =
                Mockito.spy(
                        new LinkToTextCoordinator() {
                            @Override
                            void requestSelector() {
                                // Consider solutions that will not leak implementation details to
                                // tests.
                                mLinkToTextCoordinator.mRemoteRequestStatus =
                                        RemoteRequestStatus.REQUESTED;
                                if (mIsRemoteRequestResultSet) {
                                    mLinkToTextCoordinator.onRemoteRequestCompleted(
                                            mSelector, mError, mReadyStatus);
                                }
                            }

                            @Override
                            void reshareHighlightedText() {
                                mLinkToTextCoordinator.mRemoteRequestStatus =
                                        RemoteRequestStatus.REQUESTED;
                                if (mIsRemoteRequestResultSet) {
                                    mLinkToTextCoordinator.reshareRequestCompleted(mSelector);
                                }
                            }
                        });
    }

    @Test
    public void showShareSheetTest_LinkGeneration() {
        String selector = "selector";
        String expectedUrlToShare = VISIBLE_URL + "#:~:text=selector";
        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab,
                mShareCallback,
                mChromeShareExtras,
                SHARE_START_TIME,
                VISIBLE_URL,
                SELECTED_TEXT,
                false);
        mLinkToTextCoordinator.onSelectorReady(selector);
        checkShowsShareSheetWithLink(expectedUrlToShare);
    }

    @Test
    public void showShareSheetTest_UseLinkInTitle() {
        String selector = "selector";
        String expectedUrlToShare = VISIBLE_URL + "#:~:text=selector";
        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab,
                mShareCallback,
                mChromeShareExtras,
                SHARE_START_TIME,
                VISIBLE_URL,
                SELECTED_TEXT,
                true);
        mLinkToTextCoordinator.onSelectorReady(selector);
        checkShowsShareSheetWithLink(expectedUrlToShare);
        Assert.assertEquals(
                "Title is different.",
                mActivity.getString(R.string.sharing_including_link_title_template, VISIBLE_URL),
                mLinkToTextCoordinator.getShareParams(LinkToggleState.LINK).getTitle());
    }

    @Test
    public void showShareSheetTest_LinkGenerationMultiHighlights() {
        String[] selectors = {"selector1", "selector2", "selector3"};
        String fragmentDirective =
                String.join(LinkToTextHelper.ADDITIONAL_TEXT_FRAGMENT_SELECTOR, selectors);
        String expectedUrlToShare =
                VISIBLE_URL + "#:~:text=selector1&text=selector2&text=selector3";

        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab,
                mShareCallback,
                mChromeShareExtras,
                SHARE_START_TIME,
                VISIBLE_URL,
                SELECTED_TEXT,
                false);
        mLinkToTextCoordinator.onSelectorReady(fragmentDirective);
        checkShowsShareSheetWithLink(expectedUrlToShare);
    }

    @Test
    public void showShareSheetTest_EmptySelector() {
        String selector = "";

        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab, mShareCallback, mChromeShareExtras, 1, VISIBLE_URL, SELECTED_TEXT, false);
        mLinkToTextCoordinator.onSelectorReady(selector);
        checkShowsShareSheetWithNoLink();
    }

    @Test
    public void getPreviewTextLongTest() {
        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab,
                mShareCallback,
                mChromeShareExtras,
                SHARE_START_TIME,
                VISIBLE_URL,
                SELECTED_TEXT_LONG,
                false);
        Assert.assertEquals(
                "This textbook has more freedom t...", mLinkToTextCoordinator.getPreviewText());
    }

    @Test
    public void getPreviewTextTest() {
        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab,
                mShareCallback,
                mChromeShareExtras,
                SHARE_START_TIME,
                VISIBLE_URL,
                SELECTED_TEXT,
                false);
        Assert.assertEquals("selection", mLinkToTextCoordinator.getPreviewText());
    }

    @Test
    public void shareLinkToTextTest_BlocklistUrl() {
        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab,
                mShareCallback,
                mChromeShareExtras,
                SHARE_START_TIME,
                BLOCKLIST_URL,
                SELECTED_TEXT,
                false);
        mLinkToTextCoordinator.shareLinkToText();

        // Check that shows share sheet without link to text
        checkShowsShareSheetWithNoLink();

        // Check that histogram will be recorded correctly.
        verify(mLinkToTextBridge, times(1))
                .logFailureMetrics(any(), eq(LinkGenerationError.BLOCK_LIST));
    }

    @Test
    public void shareLinkToTextTest_SubframeInExtrasWithFocusedMainFrame_FailsWithIframeError() {
        RenderFrameHost mainFrame = Mockito.mock(RenderFrameHost.class);
        RenderFrameHost subframe = Mockito.mock(RenderFrameHost.class);
        when(mainFrame.isOutermostMainFrame()).thenReturn(true);
        when(mWebContents.getMainFrame()).thenReturn(mainFrame);
        // Simulate subframe transferring focus to the main frame before Share is tapped.
        when(mWebContents.getFocusedFrame()).thenReturn(mainFrame);

        ChromeShareExtras subframeShareExtras =
                new ChromeShareExtras.Builder().setRenderFrameHost(subframe).build();
        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab,
                mShareCallback,
                subframeShareExtras,
                SHARE_START_TIME,
                VISIBLE_URL,
                SELECTED_TEXT,
                false);
        mLinkToTextCoordinator.shareLinkToText();

        checkShowsShareSheetWithNoLink();
        verify(mLinkToTextBridge, times(1))
                .logFailureMetrics(any(), eq(LinkGenerationError.I_FRAME));
    }

    @Test
    public void shareLinkToTextTest_GenerationError() {
        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab, mShareCallback, mChromeShareExtras, SHARE_START_TIME, VISIBLE_URL, "", false);
        setGenerationRemoteRequestResults(
                "",
                Integer.valueOf(LinkGenerationError.EMPTY_SELECTION),
                Integer.valueOf(LinkGenerationReadyStatus.REQUESTED_AFTER_READY));
        mLinkToTextCoordinator.shareLinkToText();

        // Check that shows share sheet without link to text
        checkShowsShareSheetWithNoLink();

        // Check that histogram will be recorded correctly.
        verify(mLinkToTextBridge, times(1))
                .logFailureMetrics(any(), eq(LinkGenerationError.EMPTY_SELECTION));
    }

    @Test
    public void shareLinkToTextTest_Timeout_BeforeRemoteRequestComplete() {
        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab, mShareCallback, mChromeShareExtras, SHARE_START_TIME, VISIBLE_URL, "", false);
        mLinkToTextCoordinator.shareLinkToText();
        mLinkToTextCoordinator.timeout();

        // Check that shows share sheet without link to text
        checkShowsShareSheetWithNoLink();

        // Check that histogram will be recorded correctly.
        verify(mLinkToTextBridge, times(1))
                .logFailureMetrics(any(), eq(LinkGenerationError.TIMEOUT));

        // Receiving generation result after timeout, should not trigger another sharesheet.
        mLinkToTextCoordinator.onRemoteRequestCompleted(
                "",
                Integer.valueOf(LinkGenerationError.EMPTY_SELECTION),
                Integer.valueOf(LinkGenerationReadyStatus.REQUESTED_BEFORE_READY));
        verify(mShareCallback, times(1)).showShareSheet(any(), any(), anyLong());

        // No new histogram is recorded.
        verify(mLinkToTextBridge, times(1)).logFailureMetrics(any(), anyInt());
        verify(mLinkToTextBridge, times(0)).logSuccessMetrics(any());
    }

    @Test
    public void shareLinkToTextTest_Timeout_AfterRemoteRequestComplete() {
        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab, mShareCallback, mChromeShareExtras, SHARE_START_TIME, VISIBLE_URL, "", false);
        setGenerationRemoteRequestResults(
                "selector",
                Integer.valueOf(LinkGenerationError.NONE),
                Integer.valueOf(LinkGenerationReadyStatus.REQUESTED_AFTER_READY));
        mLinkToTextCoordinator.shareLinkToText();

        // Check that shows share sheet without link to text
        checkShowsShareSheetWithLink(VISIBLE_URL + "#:~:text=selector");
        verify(mLinkToTextBridge, times(1)).logSuccessMetrics(any());

        // Timeout after remote request was completed should not trigger another sharesheet.
        mLinkToTextCoordinator.timeout();
        verify(mShareCallback, times(1)).showShareSheet(any(), any(), anyLong());

        // No new histogram is recorded.
        verify(mLinkToTextBridge, times(0)).logFailureMetrics(any(), anyInt());
        verify(mLinkToTextBridge, times(1)).logSuccessMetrics(any());
    }

    @Test
    public void shareLinkToTextTest_OmniboxNavigation_BeforeRemoteRequestComplete() {
        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab, mShareCallback, mChromeShareExtras, SHARE_START_TIME, VISIBLE_URL, "", false);
        mLinkToTextCoordinator.shareLinkToText();
        mLinkToTextCoordinator.onDidStartNavigationInPrimaryMainFrame(
                mTab,
                NavigationHandle.createForTesting(
                        new GURL(VISIBLE_URL),
                        /* isInPrimaryMainFrame= */ true,
                        /* isSameDocument= */ false,
                        /* isRendererInitiated= */ false,
                        PageTransition.TYPED,
                        /* hasUserGesture= */ false,
                        /* isReload= */ false));

        // check doesn't show share sheet
        verify(mShareCallback, times(0)).showShareSheet(any(), any(), anyLong());

        // Check that histogram will be recorded correctly.
        verify(mLinkToTextBridge, times(1))
                .logFailureMetrics(any(), eq(LinkGenerationError.OMNIBOX_NAVIGATION));

        // Receiving generation result should not trigger another sharesheet.
        mLinkToTextCoordinator.onRemoteRequestCompleted(
                "",
                Integer.valueOf(LinkGenerationError.EMPTY_SELECTION),
                Integer.valueOf(LinkGenerationReadyStatus.REQUESTED_BEFORE_READY));
        verify(mShareCallback, times(0)).showShareSheet(any(), any(), anyLong());

        // No new histogram is recorded.
        verify(mLinkToTextBridge, times(1)).logFailureMetrics(any(), anyInt());
        verify(mLinkToTextBridge, times(0)).logSuccessMetrics(any());
    }

    @Test
    public void shareLinkToTextTest_LinkNavigation_BeforeRemoteRequestComplete() {
        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab, mShareCallback, mChromeShareExtras, SHARE_START_TIME, VISIBLE_URL, "", false);
        mLinkToTextCoordinator.shareLinkToText();
        mLinkToTextCoordinator.onDidStartNavigationInPrimaryMainFrame(
                mTab,
                NavigationHandle.createForTesting(
                        new GURL(VISIBLE_URL),
                        /* isInPrimaryMainFrame= */ true,
                        /* isSameDocument= */ false,
                        /* isRendererInitiated= */ true,
                        PageTransition.LINK,
                        /* hasUserGesture= */ false,
                        /* isReload= */ false));

        // check doesn't show share sheet
        verify(mShareCallback, times(0)).showShareSheet(any(), any(), anyLong());

        // Check that histogram will be recorded correctly.
        verify(mLinkToTextBridge, times(1))
                .logFailureMetrics(any(), eq(LinkGenerationError.OMNIBOX_NAVIGATION));
    }

    @Test
    public void shareLinkToTextTest_Reshare_Success() {
        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab,
                mShareCallback,
                mReshareChromeShareExtras,
                SHARE_START_TIME,
                VISIBLE_URL,
                "",
                false);
        setReshareRemoteRequestResults("selector");
        mLinkToTextCoordinator.shareLinkToText();

        // Check that shows share sheet without link to text
        checkShowsShareSheetWithLink(VISIBLE_URL + "#:~:text=selector");

        // Check that histogram will be recorded correctly.
        verify(mLinkToTextBridge, times(1))
                .logLinkToTextReshareStatus(LinkToTextReshareStatus.SUCCESS);
    }

    @Test
    public void shareLinkToTextTest_Reshare_Timeout_BeforeRemoteRequestComplete() {
        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab,
                mShareCallback,
                mReshareChromeShareExtras,
                SHARE_START_TIME,
                VISIBLE_URL,
                "",
                false);
        mLinkToTextCoordinator.shareLinkToText();
        mLinkToTextCoordinator.timeout();

        // Check that shows share sheet without link to text
        checkShowsShareSheetWithNoLink();

        // Check that histogram will be recorded correctly.
        verify(mLinkToTextBridge, times(1))
                .logLinkToTextReshareStatus(LinkToTextReshareStatus.TIMEOUT);

        // Receiving generation result after timeout, should not trigger another sharesheet.
        mLinkToTextCoordinator.onReshareSelectorsRemoteRequestCompleted("");
        verify(mShareCallback, times(1)).showShareSheet(any(), any(), anyLong());

        // No new histogram is recorded.
        verify(mLinkToTextBridge, times(1)).logLinkToTextReshareStatus(anyInt());
    }

    @Test
    public void shareLinkToTextTest_Reshare_Timeout_AfterRemoteRequestComplete() {
        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab,
                mShareCallback,
                mReshareChromeShareExtras,
                SHARE_START_TIME,
                VISIBLE_URL,
                "",
                false);
        setReshareRemoteRequestResults("selector");
        mLinkToTextCoordinator.shareLinkToText();

        // Check that shows share sheet without link to text
        checkShowsShareSheetWithLink(VISIBLE_URL + "#:~:text=selector");
        verify(mLinkToTextBridge, times(1))
                .logLinkToTextReshareStatus(LinkToTextReshareStatus.SUCCESS);

        // Timeout after remote request was completed should not trigger another sharesheet.
        mLinkToTextCoordinator.timeout();
        verify(mShareCallback, times(1)).showShareSheet(any(), any(), anyLong());

        // No new histogram is recorded.
        verify(mLinkToTextBridge, times(1)).logLinkToTextReshareStatus(anyInt());
    }

    @Test
    public void shareLinkToTextTest_Reshare_OmniboxNavigation_BeforeRemoteRequestComplete() {
        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab,
                mShareCallback,
                mReshareChromeShareExtras,
                SHARE_START_TIME,
                VISIBLE_URL,
                "",
                false);
        mLinkToTextCoordinator.shareLinkToText();
        mLinkToTextCoordinator.onDidStartNavigationInPrimaryMainFrame(
                mTab,
                NavigationHandle.createForTesting(
                        new GURL(VISIBLE_URL),
                        /* isInPrimaryMainFrame= */ true,
                        /* isSameDocument= */ false,
                        /* isRendererInitiated= */ false,
                        PageTransition.TYPED,
                        /* hasUserGesture= */ false,
                        /* isReload= */ false));

        // check doesn't show share sheet
        verify(mShareCallback, times(0)).showShareSheet(any(), any(), anyLong());

        // Check that histogram will be recorded correctly.
        verify(mLinkToTextBridge, times(1))
                .logLinkToTextReshareStatus(LinkToTextReshareStatus.OMNIBOX_NAVIGATION);

        // Receiving generation result should not trigger another sharesheet.
        mLinkToTextCoordinator.onReshareSelectorsRemoteRequestCompleted("");
        verify(mShareCallback, times(0)).showShareSheet(any(), any(), anyLong());

        // No new histogram is recorded.
        verify(mLinkToTextBridge, times(1)).logLinkToTextReshareStatus(anyInt());
    }

    @Test
    public void shareLinkToTextTest_Reshare_LinkNavigation_BeforeRemoteRequestComplete() {
        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab,
                mShareCallback,
                mReshareChromeShareExtras,
                SHARE_START_TIME,
                VISIBLE_URL,
                "",
                false);
        mLinkToTextCoordinator.shareLinkToText();
        mLinkToTextCoordinator.onDidStartNavigationInPrimaryMainFrame(
                mTab,
                NavigationHandle.createForTesting(
                        new GURL(VISIBLE_URL),
                        /* isInPrimaryMainFrame= */ true,
                        /* isSameDocument= */ false,
                        /* isRendererInitiated= */ true,
                        PageTransition.LINK,
                        /* hasUserGesture= */ false,
                        /* isReload= */ false));

        // check doesn't show share sheet
        verify(mShareCallback, times(0)).showShareSheet(any(), any(), anyLong());

        // Check that histogram will be recorded correctly.
        verify(mLinkToTextBridge, times(1))
                .logLinkToTextReshareStatus(LinkToTextReshareStatus.OMNIBOX_NAVIGATION);
    }

    @Test
    public void showShareSheetTest_LinkGeneration_EmptyVisibleUrlFallbackToTabUrl() {
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);
        String selector = "selector";
        String expectedUrlToShare = JUnitTestGURLs.EXAMPLE_URL.getSpec() + "#:~:text=selector";
        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab,
                mShareCallback,
                mChromeShareExtras,
                SHARE_START_TIME,
                /* visibleUrl= */ "",
                SELECTED_TEXT,
                false);
        mLinkToTextCoordinator.onSelectorReady(selector);
        checkShowsShareSheetWithLink(expectedUrlToShare);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.TEXT_HIGHLIGHT_FULL_LINK)
    public void shareLinkToTextTest_NavigationDuringUrlRequest() {
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);

        RenderFrameHost renderFrameHost = Mockito.mock(RenderFrameHost.class);
        when(renderFrameHost.isOutermostMainFrame()).thenReturn(true);
        when(mWebContents.getMainFrame()).thenReturn(renderFrameHost);
        when(mWebContents.getFocusedFrame()).thenReturn(renderFrameHost);

        doNothing().when(renderFrameHost).getCanonicalUrlForSharing(mCallbackCaptor.capture());

        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab, mShareCallback, mChromeShareExtras, SHARE_START_TIME, VISIBLE_URL, "", false);

        setGenerationRemoteRequestResults(
                "selector",
                Integer.valueOf(LinkGenerationError.NONE),
                Integer.valueOf(LinkGenerationReadyStatus.REQUESTED_AFTER_READY));

        mLinkToTextCoordinator.shareLinkToText();

        // Verify that getCanonicalUrlForSharing was called and callback was captured.
        verify(renderFrameHost, times(1)).getCanonicalUrlForSharing(any());

        // Status should be SELECTOR_RECEIVED because we have received the selector but haven't
        // called the callback yet.
        Assert.assertEquals(
                LinkToTextCoordinator.RemoteRequestStatus.SELECTOR_RECEIVED,
                mLinkToTextCoordinator.mRemoteRequestStatus);

        // Simulate a cross-document navigation starting during the URL request.
        mLinkToTextCoordinator.onDidStartNavigationInPrimaryMainFrame(
                mTab,
                NavigationHandle.createForTesting(
                        new GURL(VISIBLE_URL),
                        /* isInPrimaryMainFrame= */ true,
                        /* isSameDocument= */ false,
                        /* isRendererInitiated= */ false,
                        PageTransition.TYPED,
                        /* hasUserGesture= */ false,
                        /* isReload= */ false));

        // Status should now be CANCELLED.
        Assert.assertEquals(
                LinkToTextCoordinator.RemoteRequestStatus.CANCELLED,
                mLinkToTextCoordinator.mRemoteRequestStatus);

        // Now trigger the captured callback with a GURL.
        mCallbackCaptor.getValue().onResult(JUnitTestGURLs.EXAMPLE_URL);

        // Status should STILL be CANCELLED (not COMPLETED).
        Assert.assertEquals(
                LinkToTextCoordinator.RemoteRequestStatus.CANCELLED,
                mLinkToTextCoordinator.mRemoteRequestStatus);

        // Verify that we did NOT show share sheet at all.
        verify(mShareCallback, times(0)).showShareSheet(any(), any(), anyLong());

        // Verify that success metrics were NOT logged.
        verify(mLinkToTextBridge, times(0)).logSuccessMetrics(any());

        // Verify that failure metrics were logged with OMNIBOX_NAVIGATION.
        verify(mLinkToTextBridge, times(1))
                .logFailureMetrics(any(), eq(LinkGenerationError.OMNIBOX_NAVIGATION));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TEXT_HIGHLIGHT_FULL_LINK)
    public void shareLinkToTextTest_FullUrlFlagEnabled_SkipsCanonicalUrl() {
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);

        RenderFrameHost renderFrameHost = Mockito.mock(RenderFrameHost.class);
        when(renderFrameHost.isOutermostMainFrame()).thenReturn(true);
        when(mWebContents.getMainFrame()).thenReturn(renderFrameHost);
        when(mWebContents.getFocusedFrame()).thenReturn(renderFrameHost);

        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab, mShareCallback, mChromeShareExtras, SHARE_START_TIME, VISIBLE_URL, "", false);

        setGenerationRemoteRequestResults(
                "selector",
                Integer.valueOf(LinkGenerationError.NONE),
                Integer.valueOf(LinkGenerationReadyStatus.REQUESTED_AFTER_READY));

        mLinkToTextCoordinator.shareLinkToText();

        verify(renderFrameHost, times(0)).getCanonicalUrlForSharing(any());
        checkShowsShareSheetWithLink(VISIBLE_URL + "#:~:text=selector");
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TEXT_HIGHLIGHT_FULL_LINK)
    public void shareLinkToTextTest_Reshare_FullUrlFlagEnabled_SkipsCanonicalUrl() {
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);

        RenderFrameHost renderFrameHost = Mockito.mock(RenderFrameHost.class);
        when(renderFrameHost.isOutermostMainFrame()).thenReturn(true);
        when(mWebContents.getMainFrame()).thenReturn(renderFrameHost);
        when(mWebContents.getFocusedFrame()).thenReturn(renderFrameHost);

        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab,
                mShareCallback,
                mReshareChromeShareExtras,
                SHARE_START_TIME,
                VISIBLE_URL,
                "",
                false);

        setReshareRemoteRequestResults("selector");
        mLinkToTextCoordinator.onReshareSelectorsRemoteRequestCompleted("selector");

        verify(renderFrameHost, times(0)).getCanonicalUrlForSharing(any());
        checkShowsShareSheetWithLink(VISIBLE_URL + "#:~:text=selector");
    }

    @Test
    @DisableFeatures(ChromeFeatureList.TEXT_HIGHLIGHT_FULL_LINK)
    public void shareLinkToTextTest_FullUrlFlagDisabled_RequestsCanonicalUrl() {
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);

        RenderFrameHost renderFrameHost = Mockito.mock(RenderFrameHost.class);
        when(renderFrameHost.isOutermostMainFrame()).thenReturn(true);
        when(mWebContents.getMainFrame()).thenReturn(renderFrameHost);
        when(mWebContents.getFocusedFrame()).thenReturn(renderFrameHost);

        doNothing().when(renderFrameHost).getCanonicalUrlForSharing(mCallbackCaptor.capture());

        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab, mShareCallback, mChromeShareExtras, SHARE_START_TIME, VISIBLE_URL, "", false);

        setGenerationRemoteRequestResults(
                "selector",
                Integer.valueOf(LinkGenerationError.NONE),
                Integer.valueOf(LinkGenerationReadyStatus.REQUESTED_AFTER_READY));

        mLinkToTextCoordinator.shareLinkToText();

        verify(renderFrameHost, times(1)).getCanonicalUrlForSharing(any());

        mCallbackCaptor.getValue().onResult(JUnitTestGURLs.EXAMPLE_URL);
        checkShowsShareSheetWithLink(JUnitTestGURLs.EXAMPLE_URL.getSpec() + "#:~:text=selector");
    }

    @Test
    @DisableFeatures(ChromeFeatureList.TEXT_HIGHLIGHT_FULL_LINK)
    public void shareLinkToTextTest_Reshare_FullUrlFlagDisabled_RequestsCanonicalUrl() {
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);

        RenderFrameHost renderFrameHost = Mockito.mock(RenderFrameHost.class);
        when(renderFrameHost.isOutermostMainFrame()).thenReturn(true);
        when(mWebContents.getMainFrame()).thenReturn(renderFrameHost);
        when(mWebContents.getFocusedFrame()).thenReturn(renderFrameHost);

        doNothing().when(renderFrameHost).getCanonicalUrlForSharing(mCallbackCaptor.capture());

        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab,
                mShareCallback,
                mReshareChromeShareExtras,
                SHARE_START_TIME,
                VISIBLE_URL,
                "",
                false);

        setReshareRemoteRequestResults("selector");
        mLinkToTextCoordinator.onReshareSelectorsRemoteRequestCompleted("selector");

        verify(renderFrameHost, times(1)).getCanonicalUrlForSharing(any());

        mCallbackCaptor.getValue().onResult(JUnitTestGURLs.EXAMPLE_URL);
        checkShowsShareSheetWithLink(JUnitTestGURLs.EXAMPLE_URL.getSpec() + "#:~:text=selector");
    }

    @Test
    public void shareLinkToTextTest_Reshare_SubframeIgnored() {
        RenderFrameHost mainFrame = Mockito.mock(RenderFrameHost.class);
        RenderFrameHost subframe = Mockito.mock(RenderFrameHost.class);
        when(mainFrame.isOutermostMainFrame()).thenReturn(true);
        when(mWebContents.getMainFrame()).thenReturn(mainFrame);

        ChromeShareExtras subframeReshareExtras =
                new ChromeShareExtras.Builder()
                        .setIsReshareHighlightedText(true)
                        .setRenderFrameHost(subframe)
                        .build();
        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab,
                mShareCallback,
                subframeReshareExtras,
                SHARE_START_TIME,
                VISIBLE_URL,
                "",
                false);
        setReshareRemoteRequestResults("selector");
        mLinkToTextCoordinator.shareLinkToText();

        verify(mLinkToTextCoordinator, times(0)).reshareHighlightedText();
        verify(mShareCallback, times(0)).showShareSheet(any(), any(), anyLong());
    }

    @Test
    public void shareLinkToTextTest_Reshare_BlocklistUrlIgnored() {
        mLinkToTextCoordinator.initLinkToTextCoordinator(
                mTab,
                mShareCallback,
                mReshareChromeShareExtras,
                SHARE_START_TIME,
                BLOCKLIST_URL,
                "",
                false);
        setReshareRemoteRequestResults("selector");
        mLinkToTextCoordinator.shareLinkToText();

        verify(mLinkToTextCoordinator, times(0)).reshareHighlightedText();
        verify(mShareCallback, times(0)).showShareSheet(any(), any(), anyLong());
    }

    @Test
    public void getExistingSelectorsForMainFrame_QueriesOnlyMainFrame() {
        RenderFrameHost mainFrame = Mockito.mock(RenderFrameHost.class);
        TextFragmentReceiver.Proxy mainProducer = Mockito.mock(TextFragmentReceiver.Proxy.class);
        when(mWebContents.getMainFrame()).thenReturn(mainFrame);
        when(mainFrame.isRenderFrameLive()).thenReturn(true);
        when(mainFrame.getInterfaceToRendererFrame(TextFragmentReceiver.MANAGER))
                .thenReturn(mainProducer);
        Mockito.doAnswer(
                        invocation -> {
                            TextFragmentReceiver.GetExistingSelectors_Response response =
                                    invocation.getArgument(0);
                            response.call(new String[] {"sel1", "sel2"});
                            return null;
                        })
                .when(mainProducer)
                .getExistingSelectors(any());

        String[] result = new String[1];
        LinkToTextHelper.getExistingSelectorsForMainFrame(mTab, s -> result[0] = s);

        Assert.assertEquals("sel1&text=sel2", result[0]);
        verify(mainFrame, times(0)).getAllRenderFrameHosts();
        verify(mainProducer, times(1)).close();
    }
}
