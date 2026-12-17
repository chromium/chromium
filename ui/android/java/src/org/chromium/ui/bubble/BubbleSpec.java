// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.bubble;

import org.chromium.build.annotations.NullMarked;
import org.chromium.ui.modaldialog.ModalDialogProperties;

/**
 * Hosting and behavioral specification for a bubble, passed alongside a standard {@link
 * ModalDialogProperties} {@link org.chromium.ui.modelutil.PropertyModel}.
 *
 * <p>Outside-touch dismissal is controlled by {@link ModalDialogProperties#CANCEL_ON_TOUCH_OUTSIDE}
 * on the paired {@link org.chromium.ui.modelutil.PropertyModel}.
 */
@NullMarked
public final class BubbleSpec {
    private final BubbleAnchor mAnchor;
    private final boolean mDismissOnNarrowResize;
    private final boolean mTabScoped;

    private BubbleSpec(BubbleAnchor anchor, boolean dismissOnNarrowResize, boolean tabScoped) {
        mAnchor = anchor;
        mDismissOnNarrowResize = dismissOnNarrowResize;
        mTabScoped = tabScoped;
    }

    public BubbleAnchor getAnchor() {
        return mAnchor;
    }

    /**
     * Whether resizing the window below the {@link BubbleManager}'s narrow-window threshold
     * dismisses this bubble.
     *
     * <p>When {@code true}, dismissal is terminal (the bubble is not re-shown if the window later
     * widens). When {@code false}, the bubble stays visible in compact centered styling and
     * restores to anchored presentation if the window widens again.
     */
    public boolean shouldDismissOnNarrowResize() {
        return mDismissOnNarrowResize;
    }

    /**
     * Whether this bubble is scoped to the active tab and should be dismissed on tab switch or when
     * leaving the browsing layout (e.g. entering Tab Switcher / Hub).
     */
    public boolean isTabScoped() {
        return mTabScoped;
    }

    /** Builder for {@link BubbleSpec}. */
    public static final class Builder {
        private final BubbleAnchor mAnchor;
        private boolean mDismissOnNarrowResize = true;
        private boolean mTabScoped = true;

        public Builder(BubbleAnchor anchor) {
            mAnchor = anchor;
        }

        public Builder setDismissOnNarrowResize(boolean dismissOnNarrowResize) {
            mDismissOnNarrowResize = dismissOnNarrowResize;
            return this;
        }

        public Builder setTabScoped(boolean tabScoped) {
            mTabScoped = tabScoped;
            return this;
        }

        public BubbleSpec build() {
            return new BubbleSpec(mAnchor, mDismissOnNarrowResize, mTabScoped);
        }
    }
}
