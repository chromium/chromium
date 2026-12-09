// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.lenient;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.UserDataHost;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.common.Referrer;
import org.chromium.url.Origin;

import java.nio.ByteBuffer;
import java.util.Map;

/** Tests for {@link TabStateExtractor}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabStateExtractorTest {
    private static final int REFERRER_POLICY = 123;
    private static final String TITLE = "test_title";
    private static final String URL = "test_url";
    private static final String REFERRER_URL = "referrer_url";

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private WebContentsState.Natives mWebContentsBridgeJni;
    @Mock private Profile mProfile;
    @Mock private Tab mTabMock;
    @Mock private WebContents mWebContentsMock;
    @Mock private Origin mMockOrigin;

    private final ByteBuffer mByteBuffer = ByteBuffer.allocateDirect(1);

    @Before
    public void setUp() {
        WebContentsStateJni.setInstanceForTesting(mWebContentsBridgeJni);
    }

    @Test
    public void testGetWebContentsState_notPending() {
        doReturn(null).when(mTabMock).getWebContentsState();
        doReturn(null).when(mTabMock).getPendingLoadParams();
        doReturn(mWebContentsMock).when(mTabMock).getWebContents();
        doReturn(mByteBuffer)
                .when(mWebContentsBridgeJni)
                .getContentsStateAsByteBuffer(eq(mWebContentsMock));

        WebContentsState result = TabStateExtractor.getWebContentsState(mTabMock);

        assertNotNull(result);
        assertEquals(WebContentsState.CONTENTS_STATE_CURRENT_VERSION, result.version());
        assertEquals(mByteBuffer, result.buffer());
    }

    @Test
    public void testGetWebContentsState_pending() {
        LoadUrlParams loadUrlParams = new LoadUrlParams(URL);
        loadUrlParams.setReferrer(new Referrer(REFERRER_URL, REFERRER_POLICY));
        loadUrlParams.setInitiatorOrigin(mMockOrigin);
        doReturn(null).when(mTabMock).getWebContentsState();
        doReturn(null).when(mTabMock).getWebContents();
        doReturn(loadUrlParams).when(mTabMock).getPendingLoadParams();
        doReturn(TITLE).when(mTabMock).getTitle();
        doReturn(mProfile).when(mTabMock).getProfile();
        doReturn(mByteBuffer)
                .when(mWebContentsBridgeJni)
                .createSingleNavigationStateAsByteBuffer(
                        eq(mProfile),
                        eq(TITLE),
                        eq(URL),
                        eq(REFERRER_URL),
                        eq(REFERRER_POLICY),
                        eq(mMockOrigin));

        WebContentsState result = TabStateExtractor.getWebContentsState(mTabMock);

        assertNotNull(result);
        assertEquals(WebContentsState.CONTENTS_STATE_CURRENT_VERSION, result.version());
        assertEquals(mByteBuffer, result.buffer());
    }

    @Test
    public void testGetWebContentsState_frozen() {
        WebContentsState webContentsState =
                new WebContentsState(mByteBuffer, WebContentsState.CONTENTS_STATE_CURRENT_VERSION);
        doReturn(webContentsState).when(mTabMock).getWebContentsState();

        WebContentsState result = TabStateExtractor.getWebContentsState(mTabMock);

        assertEquals(webContentsState, result);
    }

    @Test
    public void testGetWebContentsState_null() {
        doReturn(null).when(mTabMock).getWebContentsState();
        doReturn(null).when(mTabMock).getWebContents();
        doReturn(null).when(mTabMock).getPendingLoadParams();

        WebContentsState result = TabStateExtractor.getWebContentsState(mTabMock);

        assertNull(result);
    }

    @Test
    public void testGetWebContentsState_pendingWithWebContents() {
        ByteBuffer newByteBuffer = ByteBuffer.allocateDirect(2);
        doReturn(null).when(mTabMock).getWebContentsState();
        doReturn(mWebContentsMock).when(mTabMock).getWebContents();
        doReturn(mByteBuffer)
                .when(mWebContentsBridgeJni)
                .getContentsStateAsByteBuffer(eq(mWebContentsMock));

        LoadUrlParams loadUrlParams = new LoadUrlParams(URL);
        loadUrlParams.setReferrer(new Referrer(REFERRER_URL, REFERRER_POLICY));
        loadUrlParams.setInitiatorOrigin(mMockOrigin);
        doReturn(loadUrlParams).when(mTabMock).getPendingLoadParams();
        doReturn(TITLE).when(mTabMock).getTitle();
        doReturn(mProfile).when(mTabMock).getProfile();

        doReturn(newByteBuffer)
                .when(mWebContentsBridgeJni)
                .appendPendingNavigation(
                        eq(mProfile),
                        eq(mByteBuffer),
                        eq(WebContentsState.CONTENTS_STATE_CURRENT_VERSION),
                        eq(false),
                        eq(TITLE),
                        eq(URL),
                        eq(REFERRER_URL),
                        eq(REFERRER_POLICY),
                        eq(mMockOrigin));

        WebContentsState result = TabStateExtractor.getWebContentsState(mTabMock);

        assertNotNull(result);
        assertEquals(WebContentsState.CONTENTS_STATE_CURRENT_VERSION, result.version());
        assertEquals(newByteBuffer, result.buffer());
    }

    @Test
    public void testFrom_themeColorUsesWebContentsOverCachedTabColor() {
        doReturn(true).when(mTabMock).isInitialized();
        doReturn(new UserDataHost()).when(mTabMock).getUserDataHost();
        doReturn(true).when(mTabMock).isThemingAllowed();
        doReturn(false).when(mTabMock).isNativePage();
        doReturn(mWebContentsMock).when(mTabMock).getWebContents();
        doReturn(0xFFFF0000).when(mTabMock).getThemeColor();
        doReturn(TabState.UNSPECIFIED_THEME_COLOR).when(mWebContentsMock).getThemeColor();

        TabState state = TabStateExtractor.from(mTabMock);
        assertNotNull(state);
        assertEquals(TabState.UNSPECIFIED_THEME_COLOR, state.themeColor);

        doReturn(0xFF00FF00).when(mWebContentsMock).getThemeColor();
        state = TabStateExtractor.from(mTabMock);
        assertNotNull(state);
        assertEquals(0xFF00FF00, state.themeColor);

        doReturn(null).when(mTabMock).getWebContents();
        state = TabStateExtractor.from(mTabMock);
        assertNotNull(state);
        assertEquals(0xFFFF0000, state.themeColor);
    }

    @Test
    public void testFrom_themeColorUnspecifiedOnNativePageOrDisallowed() {
        doReturn(true).when(mTabMock).isInitialized();
        doReturn(new UserDataHost()).when(mTabMock).getUserDataHost();
        doReturn(mWebContentsMock).when(mTabMock).getWebContents();
        lenient().doReturn(0xFFFF0000).when(mTabMock).getThemeColor();
        lenient().doReturn(0xFFFF0000).when(mWebContentsMock).getThemeColor();

        doReturn(true).when(mTabMock).isThemingAllowed();
        doReturn(true).when(mTabMock).isNativePage();
        TabState state = TabStateExtractor.from(mTabMock);
        assertNotNull(state);
        assertEquals(TabState.UNSPECIFIED_THEME_COLOR, state.themeColor);

        doReturn(false).when(mTabMock).isThemingAllowed();
        lenient().doReturn(false).when(mTabMock).isNativePage();
        state = TabStateExtractor.from(mTabMock);
        assertNotNull(state);
        assertEquals(TabState.UNSPECIFIED_THEME_COLOR, state.themeColor);
    }

    @Test
    public void testFrom_extraData() {
        doReturn(true).when(mTabMock).isInitialized();
        doReturn(new UserDataHost()).when(mTabMock).getUserDataHost();
        Map<String, String> extraData = Map.of("key", "val");
        doReturn(extraData).when(mTabMock).getExtraData();
        TabState state = TabStateExtractor.from(mTabMock);
        assertNotNull(state);
        assertEquals(extraData, state.extraData);
    }

    @Test
    public void testGetWebContentsState_tabStateForTesting() {
        TabState tabState = new TabState();
        ByteBuffer byteBuffer = ByteBuffer.allocateDirect(10);
        WebContentsState webContentsState =
                new WebContentsState(byteBuffer, WebContentsState.CONTENTS_STATE_CURRENT_VERSION);
        tabState.contentsState = webContentsState;
        doReturn(123).when(mTabMock).getId();
        TabStateExtractor.setTabStateForTesting(123, tabState);

        try {
            WebContentsState result = TabStateExtractor.getWebContentsState(mTabMock);
            assertEquals(webContentsState, result);
        } finally {
            TabStateExtractor.resetTabStatesForTesting();
        }
    }
}
