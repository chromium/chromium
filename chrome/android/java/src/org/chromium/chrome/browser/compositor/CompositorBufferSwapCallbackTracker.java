// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerHost;
import org.chromium.chrome.browser.compositor.layouts.LayoutRenderHost;

import java.util.HashSet;
import java.util.Set;
import java.util.function.Supplier;

/**
 * Tracks callbacks waiting for a compositor frame's buffer swap, and tells {@link CompositorView}
 * whether the render host needs {@code didSwapBuffers()} notifications from the GPU process.
 *
 * <p>A visual update requested via {@link LayoutManagerHost#requestRender(Runnable)} travels
 * through three compositor stages before its callback (the {@link Runnable}) can run:
 *
 * <pre>
 *   LayoutManagerHost#requestRender(callback)
 *       |  Queues callback in Stage 1 (waiting for compositor layout).
 *       v
 *   LayoutRenderHost#onCompositorLayout()
 *       |  The browser process updates and finalizes its UI layer tree, then submits
 *       |  a CompositorFrame to Viz (the display compositor in the GPU process).
 *       |  Moves Stage 1 callbacks to Stage 2 (waiting for frame ack).
 *       v
 *   LayoutRenderHost#didSwapFrame()
 *       |  Viz acknowledges (CompositorImpl::DidReceiveCompositorFrameAck()) that it
 *       |  consumed the browser process's submitted frame (also triggered on frame-sink
 *       |  loss via CompositorImpl::DidLoseLayerTreeFrameSink()). Marks the first frame
 *       |  as drawn and moves Stage 2 callbacks to Stage 3 (waiting for buffer swap).
 *       v
 *   LayoutRenderHost#didSwapBuffers()
 *       |  Viz finishes drawing the aggregated frame into the back buffer and swaps
 *       |  it to Android SurfaceFlinger for display
 *       |  (viz::mojom::DisplayClient::DidCompleteSwapWithSize()).
 *       |  Runs and clears Stage 3 callbacks.
 * </pre>
 *
 * <p>Why both {@link LayoutRenderHost#didSwapFrame()} and {@link LayoutRenderHost#didSwapBuffers()}
 * are needed:
 *
 * <ul>
 *   <li>{@code didSwapBuffers()} fires on every display buffer swap, including swaps driven only by
 *       web content in a renderer process.
 *   <li>{@code didSwapFrame()} fires only for frames submitted by the browser process's UI
 *       compositor.
 *   <li>Advancing callbacks from Stage 2 to Stage 3 ensures they do not run on an unrelated buffer
 *       swap before the browser UI update has actually been drawn.
 * </ul>
 *
 * <p>Callbacks registered via {@link CompositorViewHolder#addDidSwapBuffersCallback(Runnable)}
 * bypass Stages 1 and 2: if a frame has already been drawn they run immediately; otherwise they
 * enter Stage 3 directly to run on the next buffer swap.
 */
@NullMarked
final class CompositorBufferSwapCallbackTracker {
    /**
     * Supplies the {@link CompositorView} that receives render-host {@code didSwapBuffers()}
     * subscription updates.
     */
    private final Supplier<CompositorView> mCompositorViewSupplier;

    /** Stage 1 callbacks waiting for compositor layout. See class Javadoc for details. */
    private final Set<Runnable> mPendingCompositorLayoutCallbacks = new HashSet<>();

    /**
     * Stage 2 callbacks waiting for frame acknowledgment from Viz. See class Javadoc for details.
     */
    private final Set<Runnable> mPendingFrameSwapCallbacks = new HashSet<>();

    /** Stage 3 callbacks waiting for the display buffer swap. See class Javadoc for details. */
    private final Set<Runnable> mPendingBufferSwapCallbacks = new HashSet<>();

    /**
     * Whether at least one browser-process compositor frame has completed Stage 2. See class
     * Javadoc for details.
     */
    private boolean mHasDrawnOnce;

    CompositorBufferSwapCallbackTracker(Supplier<CompositorView> compositorViewSupplier) {
        mCompositorViewSupplier = compositorViewSupplier;
    }

    /**
     * Queues a Stage 1 callback to run after its requested frame swaps buffers. See class Javadoc
     * for details.
     */
    void addCompositorLayoutCallback(Runnable callback) {
        mPendingCompositorLayoutCallbacks.add(callback);
        syncBufferSwapSubscription();
    }

    /**
     * Runs {@code callback} immediately if a frame has already been drawn, or queues it in Stage 3
     * to run on the next display buffer swap. See class Javadoc for details.
     */
    void addBufferSwapCallback(Runnable callback) {
        if (mHasDrawnOnce) {
            callback.run();
            return;
        }

        mPendingBufferSwapCallbacks.add(callback);
        syncBufferSwapSubscription();
    }

    /**
     * Marks Stage 1 complete (compositor layout finalized) and moves Stage 1 callbacks to Stage 2.
     * See class Javadoc for details.
     */
    void recordCompositorLayout() {
        mPendingFrameSwapCallbacks.addAll(mPendingCompositorLayoutCallbacks);
        mPendingCompositorLayoutCallbacks.clear();
        syncBufferSwapSubscription();
    }

    /**
     * Marks Stage 2 complete (frame acknowledged by Viz), records that a frame has been drawn, and
     * moves Stage 2 callbacks to Stage 3. See class Javadoc for details.
     */
    void recordFrameSwapped() {
        mHasDrawnOnce = true;

        mPendingBufferSwapCallbacks.addAll(mPendingFrameSwapCallbacks);
        mPendingFrameSwapCallbacks.clear();
        syncBufferSwapSubscription();
    }

    /**
     * Marks Stage 3 complete (display buffer swap finished) by running and clearing all Stage 3
     * callbacks. See class Javadoc for details.
     */
    void runBufferSwapCallbacks() {
        for (Runnable runnable : mPendingBufferSwapCallbacks) {
            runnable.run();
        }
        mPendingBufferSwapCallbacks.clear();
        syncBufferSwapSubscription();
    }

    /**
     * Returns whether at least one browser-process compositor frame has completed Stage 2. See
     * class Javadoc for details.
     */
    boolean hasDrawnOnce() {
        return mHasDrawnOnce;
    }

    /**
     * Reports to {@link CompositorView} whether the render host needs {@code didSwapBuffers()}
     * notifications from Viz: {@code true} until the first frame is drawn or while any Stage 1–3
     * callback is pending (see class Javadoc for details), and {@code false} otherwise so {@link
     * CompositorView} can disable per-swap IPCs when nothing else needs them. Must be called
     * whenever {@code mHasDrawnOnce} or any callback set changes.
     */
    private void syncBufferSwapSubscription() {
        boolean needsSwapCallback =
                !mHasDrawnOnce
                        || !mPendingCompositorLayoutCallbacks.isEmpty()
                        || !mPendingFrameSwapCallbacks.isEmpty()
                        || !mPendingBufferSwapCallbacks.isEmpty();
        mCompositorViewSupplier.get().setRenderHostNeedsDidSwapBuffersCallback(needsSwapCallback);
    }
}
