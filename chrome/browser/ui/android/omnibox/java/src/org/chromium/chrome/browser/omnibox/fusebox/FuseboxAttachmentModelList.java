// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.fusebox;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.text.TextUtils;
import android.util.ArraySet;

import androidx.annotation.CheckResult;
import androidx.annotation.VisibleForTesting;

import com.google.errorprone.annotations.MustBeClosed;

import org.chromium.base.ObserverList;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.fusebox.ComposeboxQueryControllerBridge.ContextUploadObserver;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxAttachmentRecyclerViewAdapter.FuseboxAttachmentType;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.FuseboxAttachmentButtonType;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.FuseboxTabAttachStartFailureReason;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.MobileFuseboxChipType;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.tab.utilities.TabLoadingService;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.components.contextual_search.ContextUploadErrorType;
import org.chromium.components.contextual_search.ContextUploadStatus;
import org.chromium.components.metrics.OmniboxEventProtosIntDef.PageClassification;
import org.chromium.ui.modelutil.ListObservable.ListObserver;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.SimpleRecyclerViewAdapter;

import java.util.ArrayList;
import java.util.Collections;
import java.util.Iterator;
import java.util.List;
import java.util.Set;
import java.util.function.IntSupplier;
import java.util.function.Predicate;

/**
 * A specialized container for Fusebox attachments that maintains tight coupling with {@link
 * ComposeboxQueryControllerBridge}, coordinating all operations with the backend to ensure
 * consistent state.
 */
@NullMarked
public class FuseboxAttachmentModelList
        implements ContextUploadObserver, Iterable<FuseboxAttachment> {

    /** The maximum number of attachments that can be attached at once. */
    public static final int MAX_ATTACHMENTS = 10;

    private final ModelList mModelList = new ModelList();
    private final Set<Integer> mAttachedTabIds = new ArraySet<>();
    private final ObserverList<FuseboxAttachmentChangeListener> mAttachmentChangeListeners =
            new ObserverList<>();
    private @Nullable ComposeboxQueryControllerBridge mComposeboxQueryControllerBridge;
    private @BrandedColorScheme int mBrandedColorScheme;
    private @Nullable Runnable mAttachmentUploadFailedListener;
    private IntSupplier mPageClassificationSupplier = () -> PageClassification.INVALID_SPEC;
    private int mBatchEditDepth;
    private boolean mListModified;

    /**
     * Listener invoked whenever attachments list is modified. Any changes to attachments result in
     * notification being issued, including cases where attachments are reselected.
     */
    public interface FuseboxAttachmentChangeListener {
        /** Invoked whenever attachments list is changed. */
        default void onAttachmentListChanged() {}

        /** Invoked whenever attachments upload status is changed. */
        default void onAttachmentUploadStatusChanged() {}
    }

    /**
     * Batch edit guard for try-with-resources. Ensures that when batch edit completes appropriate
     * events are emitted.
     */
    /* package */ final class BatchEditToken implements AutoCloseable {
        private BatchEditToken() {
            mBatchEditDepth++;
        }

        @Override
        public void close() {
            mBatchEditDepth--;
            if (mBatchEditDepth > 0) return;
            maybeEmitListChangedEvent(/* asResultOfChange= */ false);
        }
    }

    /** Creates a new adapter for the attachments in this list. */
    public SimpleRecyclerViewAdapter createAdapter(OmniboxResourceProvider resourceProvider) {
        return new FuseboxAttachmentRecyclerViewAdapter(mModelList, resourceProvider);
    }

    @Override
    public Iterator<FuseboxAttachment> iterator() {
        return new Iterator<>() {
            private int mIndex;

            @Override
            public boolean hasNext() {
                return mIndex < mModelList.size();
            }

            @Override
            public FuseboxAttachment next() {
                return (FuseboxAttachment) mModelList.get(mIndex++);
            }
        };
    }

    /** Returns the size of the model list. */
    public int size() {
        return mModelList.size();
    }

    /** Returns whether the model list is empty. */
    public boolean isEmpty() {
        return mModelList.isEmpty();
    }

    /** Adds a list observer. */
    public void addObserver(ListObserver<Void> observer) {
        mModelList.addObserver(observer);
    }

    /** Removes a list observer. */
    public void removeObserver(ListObserver<Void> observer) {
        mModelList.removeObserver(observer);
    }

    /** Returns the index of the FuseboxAttachment in the list. */
    @VisibleForTesting
    /* package */ int indexOf(FuseboxAttachment attachment) {
        return mModelList.indexOf(attachment);
    }

    /**
     * @param composeboxQueryControllerBridge The bridge to use for backend operations
     */
    public void setComposeboxQueryControllerBridge(
            @Nullable ComposeboxQueryControllerBridge composeboxQueryControllerBridge) {
        if (mComposeboxQueryControllerBridge == composeboxQueryControllerBridge) return;
        clear();
        if (mComposeboxQueryControllerBridge != null) {
            mComposeboxQueryControllerBridge.setContextUploadObserver(null);
        }
        mComposeboxQueryControllerBridge = composeboxQueryControllerBridge;
        if (mComposeboxQueryControllerBridge != null) {
            mComposeboxQueryControllerBridge.setContextUploadObserver(this);
        }
    }

    /**
     * Create a new batch edit token.
     *
     * <p>This method is intended to be used in a try-with-resources block to group multiple list
     * modifications. On exiting the block the token will be closed, and if any modifications were
     * made, a single change event will be emitted.
     *
     * @return A new batch edit token.
     */
    @MustBeClosed
    public BatchEditToken beginBatchEdit() {
        return new BatchEditToken();
    }

    /**
     * (Schedule a) broadcast notification informing listeners that the attachments list was
     * changed.
     *
     * <p>This method should be called from any mutator. In the event a broader set of changes are
     * expected (e.g. multiple attachments are added/removed) the change should be wrapped in a
     * try-with-resources block - see beginBatchEdit().
     *
     * @param asResultOfChange Whether the call is made because the list was changed (true), or as
     *     result of a batch edit finalization (false).
     */
    private void maybeEmitListChangedEvent(boolean asResultOfChange) {
        mListModified |= asResultOfChange;

        if (mBatchEditDepth > 0) {
            return;
        }

        if (mListModified) {
            for (var listener : mAttachmentChangeListeners) {
                listener.onAttachmentListChanged();
            }
        }

        mListModified = false;
    }

    public void setAttachmentUploadFailedListener(
            @Nullable Runnable attachmentUploadFailedListener) {
        mAttachmentUploadFailedListener = attachmentUploadFailedListener;
    }

    /** Sets the supplier of the session's raw {@link PageClassification} for metrics slicing. */
    public void setPageClassificationSupplier(IntSupplier pageClassificationSupplier) {
        mPageClassificationSupplier = pageClassificationSupplier;
    }

    /** Release all resources and mark this instance ready for recycling. */
    public void destroy() {
        setComposeboxQueryControllerBridge(null);
        mAttachmentUploadFailedListener = null;
        mPageClassificationSupplier = () -> PageClassification.INVALID_SPEC;
    }

    /**
     * @return true if a session is currently active
     */
    public boolean isSessionStarted() {
        return !isEmpty();
    }

    /** Uploads a local file attachment using transient bytes and adds it to the list. */
    boolean addFile(FuseboxAttachment attachment, byte[] fileData) {
        return addInternal(attachment, fileData);
    }

    /**
     * Adds a tab or Drive FuseboxAttachment directly, uploading it first if needed.
     *
     * @param attachment The attachment to add
     * @return Whether the attachment was successfully added.
     */
    public boolean add(FuseboxAttachment attachment) {
        return addInternal(attachment, /* fileData= */ null);
    }

    private boolean addInternal(FuseboxAttachment attachment, byte @Nullable [] fileData) {
        if (mComposeboxQueryControllerBridge == null) {
            maybeRecordTabAttachStartFailure(
                    attachment, FuseboxTabAttachStartFailureReason.SESSION_UNAVAILABLE);
            return false;
        }
        if (getRemainingAttachments() == 0) {
            maybeRecordTabAttachStartFailure(
                    attachment, FuseboxTabAttachStartFailureReason.ATTACHMENT_LIMIT_REACHED);
            return false;
        }

        // Start session if this is the first attachment
        if (isEmpty()) mComposeboxQueryControllerBridge.notifySessionStarted();

        // Upload the attachment if it doesn't have a token
        if (!attachment.uploadToBackend(
                mComposeboxQueryControllerBridge, /* bypassTabCacheThisTime= */ false, fileData)) {
            // Upload failed, abandon session if we just started it
            if (isEmpty()) mComposeboxQueryControllerBridge.notifySessionAbandoned();
            notifyAttachmentUploadFailed();
            return false;
        }

        if (attachment.type == FuseboxAttachmentType.ATTACHMENT_TAB) {
            mAttachedTabIds.add(attachment.getTabId());
        }

        attachment.model.set(FuseboxAttachmentProperties.COLOR_SCHEME, mBrandedColorScheme);
        attachment.setOnRemoveCallback(() -> removeByUser(attachment));
        mModelList.add(attachment);

        maybeEmitListChangedEvent(/* asResultOfChange= */ true);
        return true;
    }

    private void removeByUser(FuseboxAttachment attachment) {
        if (indexOf(attachment) < 0) return;
        FuseboxMetrics.recordChipRemovedByUser(MobileFuseboxChipType.ATTACHMENT);
        remove(attachment, /* isFailure= */ false);
    }

    /**
     * Removes a FuseboxAttachment from the model list and backend. This is the preferred method for
     * removing attachments.
     *
     * @param attachment The attachment to remove
     * @param isFailure Whether the removal is from a failure or a decision by the user.
     */
    public void remove(FuseboxAttachment attachment, boolean isFailure) {
        int index = indexOf(attachment);
        if (index < 0) return;
        mModelList.removeAt(index);

        if (attachment.type == FuseboxAttachmentType.ATTACHMENT_TAB) {
            mAttachedTabIds.remove(attachment.getTabId());
        }

        // Failure and abandonment metrics both skip auto-attached suggested tabs.
        if (isFailure) {
            recordAttachmentFailed(attachment);
        } else if (attachment.isAbandonedIfRemoved()) {
            FuseboxMetrics.notifyAttachmentAbandoned(attachment.startTime, attachment.buttonType);
        }

        // Always try to remove from backend using the model list's bridge
        // We have previously added attachments, so the controller must be set.
        attachment.removeFromBackend(assumeNonNull(mComposeboxQueryControllerBridge));
        if (isEmpty()) {
            assumeNonNull(mComposeboxQueryControllerBridge).notifySessionAbandoned();
        }
        maybeEmitListChangedEvent(/* asResultOfChange= */ true);
    }

    /**
     * Removes all tab attachments that are not explicitly identified.
     *
     * @param tabIdsToKeep A set of tab ids corresponding to tabs that are to be kept.
     */
    public void removeTabsNotInSet(Set<Integer> tabIdsToKeep) {
        removeIf(
                (ListItem item) -> {
                    if (item.type != FuseboxAttachmentType.ATTACHMENT_TAB) return false;
                    return !tabIdsToKeep.contains(((FuseboxAttachment) item).getTabId());
                });
    }

    /**
     * Removes FuseboxAttachments from the model list and backend that satisfy the given filter
     * predicate.
     *
     * @param filter The predicate to test each {@link ListItem} against for removal.
     */
    private void removeIf(Predicate<ListItem> filter) {
        List<FuseboxAttachment> attachmentsToRemove = new ArrayList<>();

        // Identify attachments that satisfy the filter.
        for (int index = 0; index < size(); index++) {
            FuseboxAttachment attachment = get(index);
            if (filter.test(attachment)) {
                attachmentsToRemove.add(attachment);
            }
        }

        // If nothing was found, return false.
        if (attachmentsToRemove.isEmpty()) {
            return;
        }

        // Execute removal using the existing single-item method.
        for (FuseboxAttachment attachment : attachmentsToRemove) {
            remove(attachment, /* isFailure= */ false);
        }
    }

    /**
     * Removes all attachments from the model list and backend. This is the preferred method for
     * clearing all attachments.
     */
    public void clear() {
        if (isEmpty()) return;

        // We have previously added attachments, so the controller must be set.
        for (int index = 0; index < size(); index++) {
            var attachment = get(index);
            attachment.removeFromBackend(assumeNonNull(mComposeboxQueryControllerBridge));
            if (attachment.isAbandonedIfRemoved()) {
                FuseboxMetrics.notifyAttachmentAbandoned(
                        attachment.startTime, attachment.buttonType);
            }
        }

        mAttachedTabIds.clear();

        assumeNonNull(mComposeboxQueryControllerBridge).notifySessionAbandoned();
        mModelList.clear();
        maybeEmitListChangedEvent(/* asResultOfChange= */ true);
    }

    /**
     * Retrieves the FuseboxAttachment at the specified position in this list.
     *
     * @param index index of the element to return.
     * @return the FuseboxAttachment at the specified position.
     */
    public FuseboxAttachment get(int index) {
        return (FuseboxAttachment) mModelList.get(index);
    }

    /** Returns a set of currently attached Tab IDs. */
    public Set<Integer> getAttachedTabIds() {
        return Collections.unmodifiableSet(mAttachedTabIds);
    }

    /** Removes all suggested tab chips from the model list and backend. */
    public void removeSuggestedTabs() {
        removeIf(item -> ((FuseboxAttachment) item).isSuggestedTab);
    }

    /** Apply a variant of the branded color scheme to Fusebox Attachment elements. */
    /*package */ void updateVisualsForState(@BrandedColorScheme int brandedColorScheme) {
        if (mBrandedColorScheme == brandedColorScheme) return;
        mBrandedColorScheme = brandedColorScheme;
        for (var item : this) {
            item.model.set(FuseboxAttachmentProperties.COLOR_SCHEME, brandedColorScheme);
        }
    }

    @Override
    public void onContextUploadStatusChanged(
            String token, @ContextUploadStatus int status, @ContextUploadErrorType int errorType) {
        if (TextUtils.isEmpty(token)) return;
        FuseboxAttachment pendingAttachment = findAttachmentWithToken(token);
        if (pendingAttachment == null) return;

        if (!applyUploadStatus(pendingAttachment, status, errorType)) {
            notifyAttachmentUploadFailed();
            remove(pendingAttachment, !pendingAttachment.hasUploadSucceeded());
        }

        // Emit upload status changed once nothing the user is waiting on remains in flight.
        for (int i = 0; i < size(); i++) {
            if (get(i).isAwaitingUpload()) return;
        }

        for (var listener : mAttachmentChangeListeners) {
            listener.onAttachmentUploadStatusChanged();
        }
    }

    /**
     * Records metrics and updates upload state for {@code status}; returns false if a terminal
     * failure stopped the upload.
     */
    @CheckResult
    private boolean applyUploadStatus(
            FuseboxAttachment attachment,
            @ContextUploadStatus int status,
            @ContextUploadErrorType int errorType) {
        FuseboxMetrics.recordContextUploadStatus(status);

        switch (status) {
            case ContextUploadStatus.VALIDATION_FAILED:
            case ContextUploadStatus.UPLOAD_FAILED:
            case ContextUploadStatus.UPLOAD_EXPIRED:
                FuseboxMetrics.recordContextUploadError(errorType);
                if (attachment.retryUpload(assumeNonNull(mComposeboxQueryControllerBridge))) {
                    return true;
                }
                attachment.markUploadTerminated();
                return false;
            case ContextUploadStatus.UPLOAD_SUCCESSFUL:
                // Record success once, even if the upload later expires and its retry succeeds.
                // Suggested tabs are attached automatically, so they have no attachment outcome.
                // TODO(crbug.com/594434330): Unify suggested-tab outcome metrics and callbacks.
                boolean isFirstSuccess = !attachment.hasUploadSucceeded();
                attachment.markUploadSucceeded();
                if (isFirstSuccess && !attachment.isSuggestedTab) {
                    FuseboxMetrics.notifyAttachmentSucceeded(
                            attachment.startTime,
                            attachment.buttonType,
                            mPageClassificationSupplier.getAsInt());
                    maybeRecordTabAttachmentEffectiveDuration(attachment);
                }
                return true;
            default:
                return true;
        }
    }

    /**
     * Records upload failure metrics for a user-initiated attachment. User-attached tabs still
     * record failure, while auto-attached suggested tabs are skipped because they have no user
     * attachment outcome.
     */
    private void recordAttachmentFailed(FuseboxAttachment attachment) {
        if (attachment.isSuggestedTab) return;
        FuseboxMetrics.notifyAttachmentFailed(
                attachment.startTime,
                attachment.buttonType,
                mPageClassificationSupplier.getAsInt());
    }

    /**
     * Records the end-to-end preparation latency for a tab attached via the tab picker, covering
     * any on-demand load in the picker and the subsequent upload.
     *
     * @param attachment The attachment whose upload just completed successfully.
     */
    private void maybeRecordTabAttachmentEffectiveDuration(FuseboxAttachment attachment) {
        if (attachment.buttonType != FuseboxAttachmentButtonType.TAB_PICKER) return;

        long loadDurationMs =
                TabLoadingService.getInstance().getAndClearLoadDuration(attachment.getTabId());
        FuseboxMetrics.recordTabAttachmentEffectiveDuration(
                attachment.startTime, loadDurationMs, attachment.isPartOfMultiTabSelection());
    }

    private @Nullable FuseboxAttachment findAttachmentWithToken(String token) {
        for (int i = 0; i < size(); i++) {
            FuseboxAttachment attachment = get(i);
            if (TextUtils.equals(token, attachment.getToken())) {
                return attachment;
            }
        }
        return null;
    }

    /**
     * Returns the number of attachments that generally can be added. Does not have any
     * understanding of the current request type/tool, and thus does not factor that into
     * calculations. Instead any caller will need to make appropriate decisions about this instead
     * if needed.
     */
    public int getRemainingAttachments() {
        return MAX_ATTACHMENTS - size();
    }

    private void notifyAttachmentUploadFailed() {
        if (mAttachmentUploadFailedListener != null) {
            mAttachmentUploadFailedListener.run();
        }
    }

    /** Registers the listener notified whenever attachments list is changed. */
    public void addAttachmentChangeListener(FuseboxAttachmentChangeListener listener) {
        mAttachmentChangeListeners.addObserver(listener);
    }

    /** Unregisters the listener from being notified that attachments list has been changed. */
    public void removeAttachmentChangeListener(FuseboxAttachmentChangeListener listener) {
        mAttachmentChangeListeners.removeObserver(listener);
    }

    private static void maybeRecordTabAttachStartFailure(
            FuseboxAttachment attachment, @FuseboxTabAttachStartFailureReason int reason) {
        if (attachment.type == FuseboxAttachmentType.ATTACHMENT_TAB) {
            FuseboxMetrics.recordTabAttachStartFailure(reason, attachment.buttonType);
        }
    }

    public ModelList getModelListForTesting() {
        return mModelList;
    }
}
