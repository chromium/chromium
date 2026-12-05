// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content_public.browser.test.transit;

import static org.hamcrest.MatcherAssert.assertThat;
import static org.hamcrest.Matchers.containsString;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.transit.ConditionalState.Phase;
import org.chromium.base.test.transit.Element;
import org.chromium.base.test.transit.State;
import org.chromium.base.test.transit.Triggers;
import org.chromium.build.annotations.Nullable;
import org.chromium.content_public.browser.WebContents;

import java.util.concurrent.CompletableFuture;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;
import java.util.function.Supplier;

/** Unit tests for {@link WebPage}. */
@RunWith(BaseRobolectricTestRunner.class)
public class WebPageUnitTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private WebContents mWebContents;
    @Mock private Element<WebContents> mWebContentsElement;

    private static class TestWebPage extends WebPage {
        TestWebPage() {}

        TestWebPage(Supplier<@Nullable WebContents> webContentsSupplier) {
            super(webContentsSupplier);
        }
    }

    private static class ProviderState extends State implements WebContentsElementProvider {
        private final Element<WebContents> mWebContentsElement;

        ProviderState(Element<WebContents> webContentsElement) {
            super("ProviderState");
            mWebContentsElement = webContentsElement;
        }

        @Override
        public Element<WebContents> getWebContentsElement() {
            return mWebContentsElement;
        }
    }

    @Test
    public void testGetWebContents_fromSupplier() {
        AtomicReference<@Nullable WebContents> ref = new AtomicReference<>();
        TestWebPage page = new TestWebPage(ref::get);
        page.onTransitionToStarted();
        assertNull(page.getWebContents());

        ref.set(mWebContents);
        assertSame(mWebContents, page.getWebContents());
    }

    @Test
    public void testGetWebContents_fromSupplier_ignoresParent() {
        TestWebPage page = new TestWebPage(() -> mWebContents);
        page.setParent(new State("PlainParent"));
        page.onTransitionToStarted();
        assertSame(mWebContents, page.getWebContents());

        TestWebPage pageWithProviderParent = new TestWebPage(() -> mWebContents);
        pageWithProviderParent.setParent(new ProviderState(mWebContentsElement));
        pageWithProviderParent.onTransitionToStarted();
        assertSame(mWebContents, pageWithProviderParent.getWebContents());
        verifyNoInteractions(mWebContentsElement);
    }

    @Test
    public void testConstructor_nullSupplier_throwsAssertionError() {
        assertThrows(AssertionError.class, () -> new TestWebPage(null));
    }

    @Test
    public void testGetWebContents_fromParentProvider() {
        TestWebPage page = new TestWebPage();
        page.setParent(new ProviderState(mWebContentsElement));
        page.onTransitionToStarted();
        assertNull(page.getWebContents());

        when(mWebContentsElement.get()).thenReturn(mWebContents);
        assertSame(mWebContents, page.getWebContents());
    }

    @Test
    public void testMissingParent_throwsAssertionError() {
        TestWebPage page = new TestWebPage();
        AssertionError entryError = assertThrows(AssertionError.class, page::onTransitionToStarted);
        assertThat(entryError.getMessage(), containsString("setParent()"));
        assertThat(entryError.getMessage(), containsString("declareDefaultChild()"));

        AssertionError getError = assertThrows(AssertionError.class, page::getWebContents);
        assertThat(getError.getMessage(), containsString("setParent()"));
        assertThat(getError.getMessage(), containsString("declareDefaultChild()"));
    }

    @Test
    public void testGetWebContents_afterFinished_throwsAssertionError() throws Exception {
        TestWebPage supplierPage = new TestWebPage(() -> mWebContents);
        runOffUiThread(
                () -> {
                    Triggers.noopTo().enterState(supplierPage);
                    Triggers.noopTo().exitState(supplierPage);
                });
        assertEquals(Phase.FINISHED, supplierPage.getPhase());
        AssertionError supplierError =
                assertThrows(AssertionError.class, supplierPage::getWebContents);
        assertThat(supplierError.getMessage(), containsString("FINISHED"));

        ProviderState parent = new ProviderState(mWebContentsElement);
        TestWebPage childPage = new TestWebPage();
        runOffUiThread(
                () -> {
                    Triggers.noopTo().enterState(parent);
                    try {
                        childPage.setParent(parent);
                        Triggers.noopTo().enterState(childPage);
                        Triggers.noopTo().exitState(childPage);
                        assertEquals(Phase.ACTIVE, parent.getPhase());
                        assertEquals(Phase.FINISHED, childPage.getPhase());
                        AssertionError childError =
                                assertThrows(AssertionError.class, childPage::getWebContents);
                        assertThat(childError.getMessage(), containsString("FINISHED"));
                    } finally {
                        Triggers.noopTo().exitState(parent);
                    }
                });
        verifyNoInteractions(mWebContentsElement);
    }

    private static void runOffUiThread(Runnable action) throws Exception {
        CompletableFuture.runAsync(action).get(5, TimeUnit.SECONDS);
    }

    @Test
    public void testNonProviderParent_throwsAssertionError() {
        TestWebPage page = new TestWebPage();
        page.setParent(new State("PlainParent"));
        AssertionError entryError = assertThrows(AssertionError.class, page::onTransitionToStarted);
        assertThat(entryError.getMessage(), containsString("WebContentsElementProvider"));
        assertThat(entryError.getMessage(), containsString("PlainParent"));

        AssertionError getError = assertThrows(AssertionError.class, page::getWebContents);
        assertThat(getError.getMessage(), containsString("WebContentsElementProvider"));
        assertThat(getError.getMessage(), containsString("PlainParent"));
    }

    @Test
    public void testDeclareHtmlElement_resolvesParentLazily() {
        TestWebPage page = new TestWebPage();
        HtmlElement bySelector = page.declareHtmlElement("#button");
        HtmlElement bySpec = page.declareHtmlElement(new HtmlElementSpec("host").shadow("#inner"));

        assertEquals("HTML/#button", bySelector.getId());
        assertEquals("HTML/host >> #inner", bySpec.getId());

        when(mWebContentsElement.get()).thenReturn(mWebContents);
        page.setParent(new ProviderState(mWebContentsElement));
        assertSame(mWebContents, bySelector.mWebContentsSupplier.get());
        assertSame(mWebContents, bySpec.mWebContentsSupplier.get());
    }
}
