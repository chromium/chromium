// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.bubble;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;

/**
 * Manages the stack of active bubbles in a browser window.
 *
 * <p>Unlike {@link ModalDialogManager}, multiple bubbles may be visible simultaneously. Each bubble
 * reuses a standard {@link ModalDialogProperties} {@link PropertyModel} paired with a {@link
 * BubbleSpec}.
 */
@NullMarked
public interface BubbleManager {
    /**
     * Shows a bubble using the given {@link ModalDialogProperties} {@code model} and {@link
     * BubbleSpec} {@code spec}. If the same {@code model} is already showing, brings it to the
     * front and ignores the newly passed {@code spec}.
     */
    void showBubble(PropertyModel model, BubbleSpec spec);

    /**
     * Dismisses the bubble associated with {@code model}, invoking its {@link
     * ModalDialogProperties.Controller#onDismiss} callback with {@code dismissalCause}. No-op if
     * {@code model} is null or not currently showing.
     */
    void dismissBubble(@Nullable PropertyModel model, @DialogDismissalCause int dismissalCause);

    /** Returns whether at least one bubble is currently showing. */
    boolean isShowing();

    /** Returns whether the specific {@code model} is currently showing. */
    boolean isShowing(@Nullable PropertyModel model);
}
