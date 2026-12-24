// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.view.LayoutInflater;
import android.view.View;

import androidx.annotation.LayoutRes;
import androidx.annotation.UiThread;

import org.chromium.base.ThreadUtils;
import org.chromium.base.TraceEvent;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.concurrent.ConcurrentLinkedQueue;
import java.util.concurrent.atomic.AtomicBoolean;

/**
 * Pre-builds copies of an item on the background inflation sequence, for items that have no fixed
 * place in a layout, such as tiles or list rows placed by code when data arrives. Use {@link
 * AsyncViewStub} for a single view that has a place in a layout.
 *
 * <p>The UI thread takes items one at a time and never waits: {@link #take} returns an item that is
 * ready, or builds one on the spot. The first time nothing is ready, the batch stops building, so
 * the items already built are used and the rest are built on demand. Without a call to {@link
 * #inflate}, every {@link #take} builds on the spot through the same code path.
 *
 * <p>Each item is built in its own task on the inflation sequence, which every background inflation
 * in the process shares. The next task is posted when the previous one finishes, so other
 * inflations run in between instead of waiting for the whole batch.
 *
 * <p>Items are built without a parent, so callers must set layout params before attaching a view.
 * Item construction runs on a background thread and has the same restrictions as views inflated by
 * {@link AsyncViewStub}. A batch must not be used after {@link #destroy}.
 *
 * @param <T> The type of item, usually a View or a ViewHolder.
 */
@NullMarked
public final class AsyncViewBatch<T> {
    /**
     * Creates one item of the batch, such as a view inflated from a layout or a ViewHolder. Usually
     * runs off the UI thread, so it has the same restrictions as views inflated by {@link
     * AsyncViewStub}. It can also run on the UI thread after a miss, while an item is still being
     * built in the background, so it must not share unsynchronized mutable state between calls.
     *
     * @param <T> The type of item.
     */
    public interface ItemBuilder<T> {
        /**
         * Returns a new item.
         *
         * @param inflater The inflater to create the item with.
         */
        T build(LayoutInflater inflater);
    }

    private final Context mContext;
    private final int mCount;
    private final ItemBuilder<T> mBuilder;
    // Used on the UI thread when take() finds nothing ready.
    private final LayoutInflater mUiThreadInflater;

    // Set on the UI thread by the first miss or destroy(), and read by the ItemProducer before each
    // item. With the ready queue, the only state shared between threads.
    private final AtomicBoolean mStopped = new AtomicBoolean();

    // Filled by the ItemProducer and drained by the UI thread. The field itself is only accessed on
    // the UI thread: the producer holds its own reference, so destroy() can drop the field and
    // leave items that finish late in a queue that nothing polls.
    private @Nullable ConcurrentLinkedQueue<T> mReady = new ConcurrentLinkedQueue<>();

    private boolean mStarted;
    private int mHitCount;
    private int mMissCount;

    /**
     * Returns a batch of copies of a layout.
     *
     * @param context The context to inflate with.
     * @param layoutRes The layout to inflate for each item.
     * @param count The number of items to build in the background.
     */
    public static AsyncViewBatch<View> ofLayout(
            Context context, @LayoutRes int layoutRes, int count) {
        return of(
                context,
                count,
                inflater ->
                        LayoutInflaterUtils.inflate(
                                inflater, layoutRes, /* root= */ null, /* attachToRoot= */ false));
    }

    /**
     * Returns a batch of items made by {@code builder}.
     *
     * @param context The context to inflate with.
     * @param count The number of items to build in the background.
     * @param builder Called to create each item.
     */
    public static <T> AsyncViewBatch<T> of(Context context, int count, ItemBuilder<T> builder) {
        return new AsyncViewBatch<>(context, count, builder);
    }

    private AsyncViewBatch(Context context, int count, ItemBuilder<T> builder) {
        assert count > 0;
        mContext = context;
        mCount = count;
        mBuilder = builder;
        mUiThreadInflater = AsyncLayoutInflater.createInflater(context);
    }

    /**
     * Starts building items in the background. Later calls, and calls after the batch has stopped,
     * do nothing. Callers that do not want background building skip this call.
     */
    @UiThread
    public void inflate() {
        ThreadUtils.assertOnUiThread();
        // Already building, or stopped by a miss or destroy().
        if (mStarted || mStopped.get()) return;
        mStarted = true;
        if (mCount <= 0) return;
        // Not null: destroy() sets mStopped, so this point is not reached after it.
        AsyncLayoutInflater.postOnInflationSequence(
                new ItemProducer<>(mContext, mCount, mBuilder, assumeNonNull(mReady), mStopped));
    }

    /**
     * Returns an item built in the background if one is ready. Otherwise stops the batch and builds
     * one now.
     */
    @UiThread
    public T take() {
        ThreadUtils.assertOnUiThread();
        assert mReady != null : "take() called after destroy()";
        T item = assumeNonNull(mReady).poll();
        if (item != null) {
            TraceEvent.instant("AsyncViewBatch.hit");
            mHitCount++;
            return item;
        }
        TraceEvent.instant("AsyncViewBatch.miss");
        mMissCount++;
        mStopped.set(true);
        return mBuilder.build(mUiThreadInflater);
    }

    /** Returns how many calls to {@link #take} returned an item built in the background. */
    @UiThread
    public int getHitCount() {
        ThreadUtils.assertOnUiThread();
        return mHitCount;
    }

    /**
     * Returns how many calls to {@link #take} found nothing ready and built an item on the spot.
     */
    @UiThread
    public int getMissCount() {
        ThreadUtils.assertOnUiThread();
        return mMissCount;
    }

    /**
     * Stops building and drops the items that were not taken. The batch must not be used
     * afterwards. Calling this more than once is allowed.
     */
    @UiThread
    public void destroy() {
        ThreadUtils.assertOnUiThread();
        mStopped.set(true);
        if (mReady != null) mReady.clear();
        // An item still being built lands in the producer's own queue, which nothing polls and
        // which is collected with the producer once its last run finishes.
        mReady = null;
    }

    /**
     * Fills the ready queue in the background: each run builds one item, then posts itself again at
     * the back of the inflation sequence if items remain. Created on the UI thread and then run
     * only on the inflation sequence, which runs one task at a time, so the inflater and the built
     * count carry over between runs without locking. Holds only what it is given, so it never reads
     * the batch's UI-thread state.
     */
    private static final class ItemProducer<T> implements Runnable {
        private final int mTotalCount;
        private final ItemBuilder<T> mBuilder;
        private final ConcurrentLinkedQueue<T> mReady;
        private final AtomicBoolean mStopped;
        // The background thread's inflater, reused for every item in the batch.
        private final LayoutInflater mInflater;

        private int mBuiltCount;

        ItemProducer(
                Context context,
                int totalCount,
                ItemBuilder<T> builder,
                ConcurrentLinkedQueue<T> ready,
                AtomicBoolean stopped) {
            assert totalCount > 0;
            mTotalCount = totalCount;
            mBuilder = builder;
            mReady = ready;
            mStopped = stopped;
            mInflater = AsyncLayoutInflater.createInflater(context);
        }

        @Override
        public void run() {
            // Checked before each item, so a stop takes effect after the item in progress.
            if (mStopped.get()) return;
            try (TraceEvent e = TraceEvent.scoped("AsyncViewBatch.inflate")) {
                mReady.offer(mBuilder.build(mInflater));
            }
            mBuiltCount++;
            // Rechecked so that a stop during the build above doesn't post a run that does nothing.
            boolean shouldBuildMore = mBuiltCount < mTotalCount && !mStopped.get();
            if (shouldBuildMore) AsyncLayoutInflater.postOnInflationSequence(this);
        }
    }
}
