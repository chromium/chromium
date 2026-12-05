// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content_public.browser.test.transit;

import androidx.annotation.CallSuper;

import org.chromium.base.test.transit.ConditionalState;
import org.chromium.base.test.transit.State;
import org.chromium.base.test.transit.Station;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content_public.browser.WebContents;

import java.util.function.Supplier;

/**
 * A {@link State} representing DOM elements inside a loaded web page.
 *
 * <p>Subclasses declare {@link HtmlElement}s as fields using {@link #declareHtmlElement(String)} or
 * {@link #declareHtmlElement(HtmlElementSpec)}. By default, the {@link WebContents} comes from the
 * immediate parent {@link ConditionalState}, which must implement {@link
 * WebContentsElementProvider}. States do not get a parent automatically when entered; attach one
 * before entering via {@link Station#declareDefaultChild} or {@link #setParent}. For standalone use
 * (e.g. WebView or ContentShell tests), nested {@link WebPage}s ({@code
 * parentPage::getWebContents}), or when the parent does not provide the target {@link WebContents},
 * pass a {@link Supplier} to {@link #WebPage(Supplier)}.
 */
@NullMarked
public abstract class WebPage extends State {
    private final @Nullable Supplier<@Nullable WebContents> mWebContentsSupplier;

    /**
     * Creates a {@link WebPage} backed by its parent {@link ConditionalState}, which must implement
     * {@link WebContentsElementProvider}.
     */
    protected WebPage() {
        mWebContentsSupplier = null;
    }

    /**
     * Creates a {@link WebPage} backed by {@code webContentsSupplier}, taking precedence over any
     * parent {@link ConditionalState}.
     */
    protected WebPage(Supplier<@Nullable WebContents> webContentsSupplier) {
        assert webContentsSupplier != null;
        mWebContentsSupplier = webContentsSupplier;
    }

    @CallSuper
    @Override
    protected void onTransitionToStarted() {
        super.onTransitionToStarted();
        if (mWebContentsSupplier == null) {
            requireParentProvider();
        }
    }

    /** Declares an {@link HtmlElement} matching {@code cssSelector}. */
    protected HtmlElement declareHtmlElement(String cssSelector) {
        return declareHtmlElement(new HtmlElementSpec(cssSelector));
    }

    /** Declares an {@link HtmlElement} matching {@code spec}. */
    protected HtmlElement declareHtmlElement(HtmlElementSpec spec) {
        return declareElement(new HtmlElement(spec, this::getWebContents));
    }

    /**
     * Returns the {@link WebContents} backing this page, or {@code null} if not yet available.
     *
     * <p>Uses the supplier passed to {@link #WebPage(Supplier)} if given; otherwise reads from the
     * parent {@link ConditionalState}, which must implement {@link WebContentsElementProvider}.
     */
    protected @Nullable WebContents getWebContents() {
        assert getPhase() != Phase.FINISHED : getName() + " is already FINISHED";
        if (mWebContentsSupplier != null) {
            return mWebContentsSupplier.get();
        }
        return requireParentProvider().getWebContentsElement().get();
    }

    private WebContentsElementProvider requireParentProvider() {
        // Throw AssertionError rather than Exception so instrumentation-thread Conditions (such as
        // HtmlElement's) bypass ConditionWaiter's catch (Exception) and abort the Trip immediately
        // (wrapped in TravelException) instead of retrying Condition.error() until timeout.
        // ConditionWaiter runs UI-thread Conditions via ThreadUtils.runOnUiThreadBlocking()
        // (PostTask.runSynchronously()), which wraps Errors in RuntimeException, so entry also
        // validates this in onTransitionToStarted().
        ConditionalState parent = getParent();
        if (parent == null) {
            throw new AssertionError(
                    String.format(
                            "%s has no parent; attach one via setParent() or"
                                    + " Station#declareDefaultChild(), or pass a WebContents"
                                    + " supplier",
                            getName()));
        }
        if (!(parent instanceof WebContentsElementProvider provider)) {
            throw new AssertionError(
                    String.format(
                            "%s needs a WebContents supplier or a parent that implements"
                                    + " WebContentsElementProvider, not %s",
                            getName(), parent.getName()));
        }
        return provider;
    }
}
