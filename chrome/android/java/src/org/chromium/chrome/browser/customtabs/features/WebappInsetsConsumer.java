// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.features;

import android.view.View;

import androidx.core.graphics.Insets;
import androidx.core.view.WindowInsetsCompat;

import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.insets.InsetObserver.WindowInsetsConsumer;
import org.chromium.ui.util.TokenHolder;

/**
 * Consumes system bar insets while a token is held, so the edge-to-edge root layout below draws
 * zero-height system bars instead of padding the installed web app's content. Tokens are held by
 * the paths that own the web app's edge-to-edge state: the display cutout controller and immersive
 * mode. Display cutout insets are left untouched for {@code EdgeToEdgeLayoutCoordinator}, which
 * runs directly after this consumer and pads or skips the cutout according to the window's cutout
 * mode.
 *
 * <p>Safe area computations are unaffected: they read the raw window insets via {@link
 * InsetObserver#getLastRawWindowInsets()}. IME insets are never consumed, so keyboard-driven layout
 * keeps working while edge-to-edge.
 */
@NullMarked
public class WebappInsetsConsumer implements WindowInsetsConsumer {
    private final InsetObserver mInsetObserver;
    private final TokenHolder mTokenHolder = new TokenHolder(this::onTokenUpdate);
    private final SettableNonNullObservableSupplier<Boolean> mDrawEdgeToEdgeSupplier =
            ObservableSuppliers.createNonNull(false);
    private boolean mIsDestroyed;

    /**
     * Creates the consumer and registers it on the given {@link InsetObserver} at {@link
     * InsetConsumerSource#WEB_APP_EDGE_TO_EDGE}.
     */
    public WebappInsetsConsumer(InsetObserver insetObserver) {
        mInsetObserver = insetObserver;
        mInsetObserver.addInsetsConsumer(this, InsetConsumerSource.WEB_APP_EDGE_TO_EDGE);
    }

    /** Withholds system bar insets until the token is released. */
    public int acquireEdgeToEdgeToken() {
        return mTokenHolder.acquireToken();
    }

    /** Releases a token acquired via {@link #acquireEdgeToEdgeToken()}. */
    public void releaseEdgeToEdgeToken(int token) {
        mTokenHolder.releaseToken(token);
    }

    /** Supplies whether insets are currently withheld, i.e. the web app draws edge-to-edge. */
    public NonNullObservableSupplier<Boolean> getDrawEdgeToEdgeSupplier() {
        return mDrawEdgeToEdgeSupplier;
    }

    @Override
    public WindowInsetsCompat onApplyWindowInsets(View view, WindowInsetsCompat insets) {
        if (!mDrawEdgeToEdgeSupplier.get()) return insets;

        // Display cutout insets are left for EdgeToEdgeLayoutCoordinator, which runs directly
        // after this consumer and pads or skips the cutout using its activity context.
        return new WindowInsetsCompat.Builder(insets)
                .setInsets(WindowInsetsCompat.Type.systemBars(), Insets.NONE)
                // EdgeToEdgeLayoutCoordinator falls back to these when the navigation bar insets
                // equal their ignoring-visibility counterpart (OEM bugs, immersive mode); they
                // must not re-introduce bottom padding while system bars are withheld.
                .setInsets(WindowInsetsCompat.Type.tappableElement(), Insets.NONE)
                .setInsets(WindowInsetsCompat.Type.mandatorySystemGestures(), Insets.NONE)
                .build();
    }

    /** Unregisters the consumer from the {@link InsetObserver}. */
    public void destroy() {
        mIsDestroyed = true;
        mInsetObserver.removeInsetsConsumer(this);
        mDrawEdgeToEdgeSupplier.destroy();
    }

    private void onTokenUpdate() {
        // Token holders outlive this consumer: tabs are destroyed and lifecycle observers are
        // dispatched after the activity destroys it, so releases can arrive once
        // mDrawEdgeToEdgeSupplier is already destroyed.
        if (mIsDestroyed) return;
        boolean drawEdgeToEdge = mTokenHolder.hasTokens();
        if (drawEdgeToEdge == mDrawEdgeToEdgeSupplier.get()) return;

        mDrawEdgeToEdgeSupplier.set(drawEdgeToEdge);
        mInsetObserver.retriggerOnApplyWindowInsets();
    }
}
