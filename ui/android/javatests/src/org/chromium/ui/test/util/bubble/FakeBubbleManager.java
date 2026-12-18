// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.test.util.bubble;

import android.graphics.Rect;

import org.jni_zero.CalledByNativeForTesting;
import org.jni_zero.JNINamespace;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.bubble.BubbleAnchorSlot;
import org.chromium.ui.bubble.BubbleManager;
import org.chromium.ui.bubble.BubbleManagerProvider;
import org.chromium.ui.bubble.BubbleSpec;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/** A fake {@link BubbleManager} for native and Java unit tests. */
@JNINamespace("ui")
@NullMarked
public class FakeBubbleManager implements BubbleManager {
    // Insertion-ordered map where the last entry is the topmost (most recently shown/raised)
    // bubble.
    private final LinkedHashMap<PropertyModel, BubbleSpec> mActiveBubbles = new LinkedHashMap<>();
    private @Nullable BubbleSpec mLastShownSpec;
    private int mShowCount;
    private @DialogDismissalCause int mLastDismissalCause = DialogDismissalCause.UNKNOWN;
    private boolean mDismissSynchronouslyOnShow;

    @CalledByNativeForTesting
    private static FakeBubbleManager createAndAttach(WindowAndroid window) {
        FakeBubbleManager manager = new FakeBubbleManager();
        BubbleManagerProvider.attach(window, manager);
        return manager;
    }

    @CalledByNativeForTesting
    public void detach() {
        BubbleManagerProvider.detach(this);
    }

    /**
     * Dismisses all active bubbles with {@link DialogDismissalCause#ACTIVITY_DESTROYED} and
     * detaches.
     */
    @CalledByNativeForTesting
    public void destroy() {
        dismissAllBubbles(DialogDismissalCause.ACTIVITY_DESTROYED);
        detach();
    }

    @CalledByNativeForTesting
    public void setDismissSynchronouslyOnShow(boolean dismissSynchronously) {
        mDismissSynchronouslyOnShow = dismissSynchronously;
    }

    @Override
    public void showBubble(PropertyModel model, BubbleSpec spec) {
        // Remove before re-inserting so an already-showing bubble moves to the front while
        // preserving its original BubbleSpec (per BubbleManager#showBubble contract).
        BubbleSpec existingSpec = mActiveBubbles.remove(model);
        BubbleSpec effectiveSpec = existingSpec != null ? existingSpec : spec;
        mActiveBubbles.put(model, effectiveSpec);
        mLastShownSpec = effectiveSpec;
        mShowCount++;
        if (mDismissSynchronouslyOnShow) {
            dismissBubble(model, DialogDismissalCause.TOUCH_OUTSIDE);
        }
    }

    @Override
    public void dismissBubble(@Nullable PropertyModel model, @DialogDismissalCause int cause) {
        if (model == null || !mActiveBubbles.containsKey(model)) return;
        mActiveBubbles.remove(model);
        mLastDismissalCause = cause;
        ModalDialogProperties.Controller controller = model.get(ModalDialogProperties.CONTROLLER);
        if (controller != null) {
            controller.onDismiss(model, cause);
        }
    }

    /** Dismisses all active bubbles in LIFO (top-to-bottom) order. */
    public void dismissAllBubbles(@DialogDismissalCause int cause) {
        List<PropertyModel> models = new ArrayList<>(mActiveBubbles.keySet());
        for (int i = models.size() - 1; i >= 0; i--) {
            dismissBubble(models.get(i), cause);
        }
    }

    @Override
    @CalledByNativeForTesting
    public boolean isShowing() {
        return !mActiveBubbles.isEmpty();
    }

    @Override
    public boolean isShowing(@Nullable PropertyModel model) {
        return model != null && mActiveBubbles.containsKey(model);
    }

    @CalledByNativeForTesting
    public int getActiveBubbleCount() {
        return mActiveBubbles.size();
    }

    /** Returns the topmost active bubble model, or null if none is showing. */
    public @Nullable PropertyModel getShownModel() {
        PropertyModel top = null;
        for (PropertyModel model : mActiveBubbles.keySet()) {
            top = model;
        }
        return top;
    }

    /** Returns the spec for the topmost active bubble, or the last shown spec if none is active. */
    public @Nullable BubbleSpec getShownSpec() {
        BubbleSpec top = null;
        for (Map.Entry<PropertyModel, BubbleSpec> entry : mActiveBubbles.entrySet()) {
            top = entry.getValue();
        }
        return top != null ? top : mLastShownSpec;
    }

    @CalledByNativeForTesting
    public int getShowCount() {
        return mShowCount;
    }

    @CalledByNativeForTesting
    public @BubbleAnchorSlot int getAnchorSlot() {
        BubbleSpec spec = getShownSpec();
        assert spec != null;
        return spec.getAnchor().getSlot();
    }

    @CalledByNativeForTesting
    public boolean hasAnchorWindowRectDp() {
        BubbleSpec spec = getShownSpec();
        assert spec != null;
        return spec.getAnchor().getWindowRectDp() != null;
    }

    @CalledByNativeForTesting
    public int[] getAnchorWindowRectDp() {
        BubbleSpec spec = getShownSpec();
        assert spec != null;
        Rect rect = spec.getAnchor().getWindowRectDp();
        if (rect == null) return new int[0];
        return new int[] {rect.left, rect.top, rect.right, rect.bottom};
    }

    @CalledByNativeForTesting
    public boolean getCancelOnTouchOutside() {
        PropertyModel top = getShownModel();
        assert top != null;
        return top.get(ModalDialogProperties.CANCEL_ON_TOUCH_OUTSIDE);
    }

    @CalledByNativeForTesting
    public boolean shouldDismissOnNarrowResize() {
        BubbleSpec spec = getShownSpec();
        assert spec != null;
        return spec.shouldDismissOnNarrowResize();
    }

    @CalledByNativeForTesting
    public boolean isTabScoped() {
        BubbleSpec spec = getShownSpec();
        assert spec != null;
        return spec.isTabScoped();
    }

    @CalledByNativeForTesting
    public void clickPositiveButton() {
        PropertyModel top = getShownModel();
        assert top != null;
        top.get(ModalDialogProperties.CONTROLLER)
                .onClick(top, ModalDialogProperties.ButtonType.POSITIVE);
    }

    @CalledByNativeForTesting
    public void clickNegativeButton() {
        PropertyModel top = getShownModel();
        assert top != null;
        top.get(ModalDialogProperties.CONTROLLER)
                .onClick(top, ModalDialogProperties.ButtonType.NEGATIVE);
    }

    @CalledByNativeForTesting
    public void dismiss(@DialogDismissalCause int dismissalCause) {
        dismissBubble(getShownModel(), dismissalCause);
    }

    @CalledByNativeForTesting
    public @DialogDismissalCause int getLastDismissalCause() {
        return mLastDismissalCause;
    }
}
