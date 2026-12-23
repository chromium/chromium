// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor;

import android.app.Activity;
import android.view.DragAndDropPermissions;
import android.view.DragEvent;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.embedder_support.view.ContentView;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.EventOffsetHandler;
import org.chromium.ui.base.ViewAndroidDelegate;
import org.chromium.ui.dragdrop.DragAndDropPermissionsUtils;
import org.chromium.ui.dragdrop.DragStateTracker;

import java.util.ArrayList;
import java.util.List;
import java.util.function.Supplier;

/** Handles drag-and-drop events for {@link CompositorViewHolder}. */
@NullMarked
final class CompositorDragAndDropHandler {
    /** Supplies the parent {@link Activity} of {@link CompositorViewHolder}. */
    private final Supplier<@Nullable Activity> mActivitySupplier;

    /** Same instance of the foreground tab holders array in {@link CompositorViewHolder}. */
    private final ForegroundTabHolder[] mForegroundTabHolders;

    /**
     * The {@link ContentView} that the current drag started from. Used to send it {@link
     * DragEvent#ACTION_DRAG_ENDED} if it was removed from the view hierarchy during the drag (e.g.
     * its tab was switched away from), since Android only sends that event to attached views.
     */
    private @Nullable ContentView mDragSourceContentView;

    /**
     * Permissions for content URIs from drop events. Permissions are held until {@link
     * CompositorViewHolder} is shut down (when the activity is destroyed) so that tabs opened from
     * a drop can load and reload the dropped URIs. Android also revokes them when the activity is
     * destroyed.
     */
    private final List<DragAndDropPermissions> mDragAndDropPermissions = new ArrayList<>();

    CompositorDragAndDropHandler(
            Supplier<@Nullable Activity> activitySupplier,
            ForegroundTabHolder[] foregroundTabHolders) {
        mActivitySupplier = activitySupplier;
        mForegroundTabHolders = foregroundTabHolders;
    }

    /**
     * Prepares drag-and-drop state before {@link CompositorViewHolder} dispatches a {@link
     * DragEvent}.
     */
    void prepareDispatch(DragEvent e) {
        // A drag can move from one foreground tab to the other, so every foreground tab gets the
        // offsets.
        for (ForegroundTabHolder holder : mForegroundTabHolders) {
            EventOffsetHandler handler = holder.getEventOffsetHandler();
            if (handler != null) handler.onPreDispatchDragEvent(e.getAction(), 0.f, 0.f);
        }

        if (e.getAction() == DragEvent.ACTION_DRAG_STARTED) {
            startTrackingDrag();
        } else if (e.getAction() == DragEvent.ACTION_DROP) {
            requestPermissions(e);
        }
    }

    /**
     * Finalizes drag-and-drop state after {@link CompositorViewHolder} dispatches a {@link
     * DragEvent}.
     */
    void finishDispatch(DragEvent e) {
        if (e.getAction() == DragEvent.ACTION_DRAG_ENDED) {
            stopTrackingDrag(e);
        }

        for (ForegroundTabHolder holder : mForegroundTabHolders) {
            EventOffsetHandler handler = holder.getEventOffsetHandler();
            if (handler != null) handler.onPostDispatchDragEvent(e.getAction());
        }
    }

    /** Releases any {@link DragAndDropPermissions} currently held. */
    void releasePermissions() {
        for (DragAndDropPermissions permissions : mDragAndDropPermissions) {
            permissions.release();
        }
        mDragAndDropPermissions.clear();
    }

    private void startTrackingDrag() {
        mDragSourceContentView = null;

        for (ForegroundTabHolder holder : mForegroundTabHolders) {
            ContentView contentView = holder.getContentView();
            if (isDragStartedFrom(contentView)) {
                mDragSourceContentView = contentView;
                return;
            }
        }
    }

    private void stopTrackingDrag(DragEvent e) {
        ContentView source = mDragSourceContentView;
        mDragSourceContentView = null;

        // The drag state resets once the drag source handles ACTION_DRAG_ENDED, so this only runs
        // if the source didn't get the event, e.g. because it was removed from the view hierarchy.
        if (source == null || !isDragStartedFrom(source)) return;

        // Detaching a view mid-drag clears its interest in the drag, so ViewGroup#dispatchDragEvent
        // would drop this event. Without the following logic, the WebContents of the drag source
        // stays in drag mode and ignores input, so deliver the drag event the way
        // View#dispatchDragEvent does: to the drag listeners, then to the view itself.
        if (!source.onDrag(source, e)) {
            source.onDragEvent(e);
        }
    }

    /**
     * Requests {@link DragAndDropPermissions} for a {@link DragEvent}, retains them until {@link
     * #releasePermissions()}, and notifies the foreground tab whether permissions were granted.
     */
    private void requestPermissions(DragEvent e) {
        Activity activity = mActivitySupplier.get();
        DragAndDropPermissions permissions =
                activity != null
                        ? DragAndDropPermissionsUtils.requestPermissions(activity, e)
                        : null;
        if (permissions != null) {
            mDragAndDropPermissions.add(permissions);
        }

        // Content URIs in the drop are only used if this drop granted permissions for them.
        // TODO(crbug.com/590252660): Tell the foreground tab that gets the drop.
        WebContents webContents = mForegroundTabHolders[0].getWebContents();
        if (webContents != null) {
            webContents.getEventForwarder().setDropUriPermissionsGranted(permissions != null);
        }
    }

    /** Returns whether a drag started from the given {@link ContentView} and hasn't ended there. */
    private static boolean isDragStartedFrom(@Nullable ContentView contentView) {
        WebContents webContents = contentView != null ? contentView.getWebContents() : null;
        if (webContents == null || webContents.isDestroyed()) return false;

        ViewAndroidDelegate delegate = webContents.getViewAndroidDelegate();
        DragStateTracker tracker = delegate != null ? delegate.getDragStateTracker() : null;
        return tracker != null && tracker.isDragStarted();
    }
}
