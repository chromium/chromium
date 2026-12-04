// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.share.link_to_text;

import android.app.Activity;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mockito;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.WebContents;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

/** Tests for {@link LinkToTextHelper}. */
@RunWith(BaseRobolectricTestRunner.class)
public class LinkToTextHelperTest {
    private static final String VISIBLE_URL = JUnitTestGURLs.EXAMPLE_URL.getSpec();
    private Activity mActivity;

    @Before
    public void setUpTest() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
    }

    @Test
    public void getUrlToShareTest() {
        String selector = "selector";
        String expectedUrlToShare = VISIBLE_URL + "#:~:text=selector";
        Assert.assertEquals(
                expectedUrlToShare, LinkToTextHelper.getUrlToShare(VISIBLE_URL, selector));
    }

    @Test
    public void getUrlToShareTest_URLWithFragment() {
        String selector = "selector";
        String expectedUrlToShare = VISIBLE_URL + "#:~:text=selector";
        Assert.assertEquals(
                expectedUrlToShare,
                LinkToTextHelper.getUrlToShare(VISIBLE_URL + "#elementid", selector));
    }

    @Test
    public void getUrlToShareTest_EmptySelector() {
        String selector = "";
        String expectedUrlToShare = VISIBLE_URL;
        Assert.assertEquals(
                expectedUrlToShare, LinkToTextHelper.getUrlToShare(VISIBLE_URL, selector));
    }

    @Test
    public void hasTextFragment() {
        GURL url = new GURL(VISIBLE_URL + "#:~:text=selector");
        Assert.assertEquals(true, LinkToTextHelper.hasTextFragment(url));
    }

    @Test
    public void hasTextFragment_URLWithNoTextSelector() {
        GURL url = new GURL(VISIBLE_URL);
        Assert.assertEquals(false, LinkToTextHelper.hasTextFragment(url));
    }

    @Test
    public void isOutermostMainFrameTest() {
        WebContents webContents = Mockito.mock(WebContents.class);
        RenderFrameHost mainFrame = Mockito.mock(RenderFrameHost.class);
        RenderFrameHost subframe = Mockito.mock(RenderFrameHost.class);
        Mockito.when(webContents.getMainFrame()).thenReturn(mainFrame);
        Mockito.when(mainFrame.isOutermostMainFrame()).thenReturn(true);
        Mockito.when(subframe.isOutermostMainFrame()).thenReturn(false);

        Assert.assertTrue(LinkToTextHelper.isOutermostMainFrame(webContents, mainFrame));
        Assert.assertFalse(LinkToTextHelper.isOutermostMainFrame(webContents, subframe));
        Assert.assertFalse(LinkToTextHelper.isOutermostMainFrame(webContents, null));
        Assert.assertFalse(LinkToTextHelper.isOutermostMainFrame(null, mainFrame));

        Mockito.when(mainFrame.isOutermostMainFrame()).thenReturn(false);
        Assert.assertFalse(LinkToTextHelper.isOutermostMainFrame(webContents, mainFrame));
    }
}
