// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.autofill;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.content.Context;
import android.graphics.Matrix;
import android.graphics.Rect;
import android.graphics.RectF;
import android.os.Build;
import android.os.Build.VERSION_CODES;
import android.os.Bundle;
import android.util.SparseArray;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewStructure;
import android.view.autofill.AutofillValue;

import androidx.annotation.RequiresApi;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.StrictModeContext;
import org.chromium.base.metrics.ScopedSysTraceEvent;
import org.chromium.base.version_info.VersionInfo;
import org.chromium.build.annotations.NullUnmarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.autofill.AutofillPopup.AutofillDropdownItem;
import org.chromium.components.autofill.AutofillRequest.FocusField;
import org.chromium.content_public.browser.RenderCoordinates;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsAccessibility;
import org.chromium.ui.base.ViewAndroidDelegate;
import org.chromium.ui.base.WindowAndroid;

import java.lang.ref.WeakReference;

/**
 * This class works with Android autofill service to fill web form, it doesn't use Chrome's autofill
 * service or suggestion UI. All methods are supposed to be called in UI thread.
 *
 * <p>AutofillProvider handles one autofill session at time, each call of startAutofillSession
 * cancels previous session and starts a new one, the calling of other methods shall associate with
 * current session.
 *
 * <p>This class doesn't have 1:1 mapping to native AndroidAutofillProvider; the normal ownership
 * model is that this object is owned by the embedder-specific Java WebContents wrapper (e.g.,
 * AwContents.java in //android_webview), and AndroidAutofillProvider is owned by the
 * embedder-specific C++ WebContents wrapper (e.g., native AwContents in //android_webview).
 */
@NullUnmarked
@JNINamespace("autofill")
public class AutofillProvider {
    /**
     * Factory interface for testing. AutofillManagerWrapper must be created in AutofillProvider
     * constructor.
     */
    public interface AutofillManagerWrapperFactoryForTesting {
        AutofillManagerWrapper create(Context context);
    }

    private static AutofillManagerWrapperFactoryForTesting sAutofillManagerFactoryForTesting;

    private final String mProviderName;

    /**
     * Do not use this object directly as it may not be initialized. Use the {@link
     * #getAutofillManagerWrapper()} method instead.
     */
    private AutofillManagerWrapper mAutofillManager;

    private ViewGroup mContainerView;
    private WebContents mWebContents;

    private AutofillRequest mRequest;
    private long mNativeAutofillProvider;
    private AutofillProviderUMA mAutofillUMA;
    private AutofillManagerWrapper.InputUiObserver mInputUiObserver;
    private @Nullable Callback<String> mServicePackageNameCallback;
    private long mAutofillTriggeredTimeMillis;
    private WeakReference<Context> mContextRef; // Use `getContext()` to access the Context.
    private AutofillPopup mDatalistPopup;
    private @Nullable AutofillDropdownItem[] mDatalistSuggestions;
    private WebContentsAccessibility mWebContentsAccessibility;
    private View mAnchorView;
    private PrefillRequest mPrefillRequest;
    // Whether onProvideAutofillVirtualStructure has been called for the current PrefillRequest.
    // Used solely for metrics.
    private boolean mStructureProvidedForPrefillRequest;

    public AutofillProvider(
            WeakReference<Context> contextRef,
            ViewGroup containerView,
            WebContents webContents,
            String providerName) {
        mWebContents = webContents;
        mProviderName = providerName;
        try (ScopedSysTraceEvent e = ScopedSysTraceEvent.scoped("AutofillProvider.constructor")) {
            switchToContext(contextRef);
            mContainerView = containerView;
        }
        initializeNativeAutofillProvider(webContents);
    }

    /**
     * Reinitializes the autofill framework to use the new context and resets any active session.
     * The context may change both on Chrome (as a tab attaches to or detaches from a window) and on
     * WebView (when WebView content is reparented to another WebView or Activity, or when a {@link
     * android.content.MutableContextWrapper}'s base context changes), and may temporarily be null.
     *
     * @param context a {@link WeakReference} to a {@link Context} or null.
     */
    public void switchToContext(WeakReference<Context> context) {
        if (mNativeAutofillProvider != 0) {
            AutofillProviderJni.get().onSessionEndedByContextSwitch(mNativeAutofillProvider);
        }
        reset();
        mContextRef = assumeNonNull(context);
        if (mAutofillUMA != null) mAutofillUMA.recordSession();
        if (mAutofillManager != null) {
            mAutofillManager.destroy();
            mAutofillManager.removeInputUiObserver(mInputUiObserver);
        }
        mAutofillManager = null;
        mAutofillUMA = null;
        mInputUiObserver = null;
        if (sAutofillManagerFactoryForTesting == null
                && AndroidAutofillFeatures.ANDROID_AUTOFILL_LAZY_FRAMEWORK_WRAPPER.isEnabled()) {
            return; // Only use lazy initialization when outside tests.
        }

        initializeFrameworkWrapper();
    }

    private void initializeFrameworkWrapper() {
        if (mAutofillManager != null) return;
        AutofillManagerWrapper wrapper =
                sAutofillManagerFactoryForTesting != null
                        ? sAutofillManagerFactoryForTesting.create(getContext())
                        : new AutofillManagerWrapper(getContext());
        mAutofillManager = wrapper;
        maybeInitializeUmaRecorder();
        maybeInitializeInputObserver();
        wrapper.setOnServiceInfoUpdated(
                () -> {
                    if (mAutofillManager != wrapper) return;
                    if (mAutofillUMA != null) {
                        mAutofillUMA.setCurrentProvider(
                                wrapper.isAwGCurrentAutofillService(), wrapper.getPackageName());
                    }
                    if (mServicePackageNameCallback != null) {
                        mServicePackageNameCallback.onResult(wrapper.getPackageName());
                    }
                });
        if (mServicePackageNameCallback != null && wrapper.hasServiceInfo()) {
            mServicePackageNameCallback.onResult(wrapper.getPackageName());
        }
    }

    /**
     * Sets a callback invoked on the UI thread with the active autofill service package name (or
     * empty string if none) once known and whenever it is refreshed.
     */
    public void setServicePackageNameCallback(@Nullable Callback<String> callback) {
        mServicePackageNameCallback = callback;
        if (callback != null && mAutofillManager != null && mAutofillManager.hasServiceInfo()) {
            callback.onResult(mAutofillManager.getPackageName());
        }
    }

    private void maybeInitializeUmaRecorder() {
        if (mAutofillUMA != null) return;
        mAutofillUMA =
                new AutofillProviderUMA(
                        getContext(),
                        mAutofillManager.isAwGCurrentAutofillService(),
                        mAutofillManager.getPackageName());
    }

    private void maybeInitializeInputObserver() {
        if (mInputUiObserver != null || mAutofillManager == null) return;
        // AutofillManagerWrapper calls InputUiObserver.onInputUiShown() when the framework
        // reports AutofillCallback.EVENT_INPUT_SHOWN, i.e. the autofill dropdown or inline
        // suggestions were shown. The event is not filtered by view, so it is attributed to
        // the live session (mRequest) as an approximation.
        mInputUiObserver =
                () -> {
                    // Not need to report suggestion window displayed if there is no live
                    // autofill session.
                    if (mRequest == null) return;
                    mAutofillUMA.onSuggestionDisplayed(
                            System.currentTimeMillis() - mAutofillTriggeredTimeMillis);
                    if (mNativeAutofillProvider != 0) {
                        AutofillProviderJni.get().onDidShowSuggestions(mNativeAutofillProvider);
                    }
                };

        mAutofillManager.addInputUiObserver(mInputUiObserver);
    }

    public void destroy() {
        mServicePackageNameCallback = null;
        if (mAutofillUMA != null) mAutofillUMA.recordSession();
        detachFromJavaAutofillProvider();
        if (mAutofillManager != null) {
            mAutofillManager.destroy();
        }
    }

    /**
     * Invoked when container view is changed.
     *
     * @param containerView new container view.
     */
    public void onContainerViewChanged(ViewGroup containerView) {
        mContainerView = containerView;
    }

    /**
     * Invoked when autofill service needs the form structure.
     *
     * @param structure see View.onProvideAutofillVirtualStructure()
     * @param flags see View.onProvideAutofillVirtualStructure()
     */
    public void onProvideAutoFillVirtualStructure(ViewStructure structure, int flags) {
        // This method could be called for the session started by the native
        // control outside of the scope of autofill, e.g. the URL bar, in this case, we simply
        // return.
        if (mRequest == null && mPrefillRequest == null) return;

        Bundle bundle = structure.getExtras();
        if (bundle != null) {
            bundle.putCharSequence("VIRTUAL_STRUCTURE_PROVIDER_NAME", mProviderName);
            bundle.putCharSequence(
                    "VIRTUAL_STRUCTURE_PROVIDER_VERSION", VersionInfo.getProductVersion());

            if (mRequest != null && mRequest.getAutofillHintsService() != null) {
                bundle.putBinder(
                        "AUTOFILL_HINTS_SERVICE", mRequest.getAutofillHintsService().getBinder());
            }
        }
        // We should have one of them available here, we start with AutofillRequest as it should be
        // available only if we started a session.
        FormData form;
        short focusFieldIndex = -1;
        if (mRequest != null) {
            form = mRequest.getForm();
            focusFieldIndex =
                    mRequest.getFocusField() != null ? mRequest.getFocusField().fieldIndex : -1;
            mAutofillUMA.onVirtualStructureProvided();
        } else {
            form = mPrefillRequest.getForm();
            mStructureProvidedForPrefillRequest = true;
        }
        form.fillViewStructure(structure, focusFieldIndex);
        if (AutofillManagerWrapper.isLoggable()) {
            AutofillManagerWrapper.log(
                    "onProvideAutoFillVirtualStructure fields:" + structure.getChildCount());
        }
    }

    /**
     * Invoked when autofill value is available, AutofillProvider shall fill the form with the
     * provided values.
     *
     * @param values the array of autofill values, the key is virtual id of form field.
     */
    public void autofill(final SparseArray<AutofillValue> values) {
        if (mNativeAutofillProvider != 0 && mRequest != null && mRequest.autofill(values)) {
            autofill(mNativeAutofillProvider);
            if (AutofillManagerWrapper.isLoggable()) {
                AutofillManagerWrapper.log("autofill values:" + values.size());
            }
            mAutofillUMA.onAutofill();
        }
    }

    /**
     * @return whether query autofill suggestion.
     */
    public boolean shouldQueryAutofillSuggestion() {
        return mRequest != null
                && mRequest.getFocusField() != null
                && !getAutofillManagerWrapper().isAutofillInputUiShowing();
    }

    public boolean shouldOfferPasskeyEntry() {
        return mNativeAutofillProvider != 0
                && AutofillProviderJni.get().hasPasskeyRequest(mNativeAutofillProvider);
    }

    public void triggerPasskeyRequest() {
        if (mNativeAutofillProvider != 0) {
            AutofillProviderJni.get().onTriggerPasskeyRequest(mNativeAutofillProvider);
        }
    }

    public void queryAutofillSuggestion() {
        if (shouldQueryAutofillSuggestion()) {
            FocusField focusField = mRequest.getFocusField();
            @Nullable Rect clampedBounds = clampToVisibleBounds(focusField.absBound);
            if (clampedBounds == null) return;
            maybeRefetchAutofillManager();
            getAutofillManagerWrapper()
                    .requestAutofill(
                            mContainerView,
                            mRequest.getFieldVirtualId(focusField.fieldIndex),
                            clampedBounds);
        }
    }

    public static void setAutofillManagerWrapperFactoryForTesting(
            AutofillManagerWrapperFactoryForTesting factory) {
        sAutofillManagerFactoryForTesting = factory;
        ResettersForTesting.register(() -> sAutofillManagerFactoryForTesting = null);
    }

    public void replaceAutofillManagerWrapperForTesting(AutofillManagerWrapper wrapper) {
        mAutofillManager = wrapper;
    }

    /**
     * Sends a prefill (cache) request to the Android Autofill Framework.
     *
     * @param form the form to send the prefill request for.
     */
    @CalledByNative
    public void sendPrefillRequest(FormData form) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.UPSIDE_DOWN_CAKE) return;
        // Return early if there's a session running already.
        if (mRequest != null && mRequest.getFocusField() != null) {
            return;
        }

        transformFormFieldToContainViewCoordinates(form);
        mPrefillRequest = new PrefillRequest(form);
        mStructureProvidedForPrefillRequest = false;

        maybeRefetchAutofillManager();
        getAutofillManagerWrapper()
                .notifyVirtualViewsReady(mContainerView, mPrefillRequest.getPrefillHints());
    }

    /**
     * Invoked when filling form is need. AutofillProvider shall ask autofill service for the values
     * with which to fill the form.
     *
     * @param formData the form needs to fill.
     * @param focus the index of focus field in formData
     * @param x the boundary of focus field.
     * @param y the boundary of focus field.
     * @param width the boundary of focus field.
     * @param height the boundary of focus field.
     * @param hasServerPrediction whether the server prediction arrived.
     */
    @CalledByNative
    public void startAutofillSession(
            FormData formData,
            int focus,
            float x,
            float y,
            float width,
            float height,
            boolean hasServerPrediction) {
        Rect absBound = transformToWindowBounds(new RectF(x, y, x + width, y + height));
        hideDatalistPopup();
        if (mRequest != null) notifyViewExitBeforeDestroyRequest();

        transformFormFieldToContainViewCoordinates(formData);
        initializeFrameworkWrapper();
        maybeRefetchAutofillManager();
        mAutofillUMA.onSessionStarted(getAutofillManagerWrapper().isDisabled());
        mRequest =
                new AutofillRequest(
                        formData, new FocusField((short) focus, absBound), hasServerPrediction);
        if (maybeShowBottomSheet(focus)) {
            mAutofillUMA.onBottomSheetShown();
        } else {
            notifyVirtualViewEntered(mContainerView, focus, absBound);
        }
        // A prefill request is only valid for the first session started after it is sent;
        // clear it so a later session that recycles the same session ID cannot match it.
        mPrefillRequest = null;
        if (hasServerPrediction) {
            mAutofillUMA.onServerTypeAvailable(formData, /* afterSessionStarted= */ false);
        }
        mAutofillTriggeredTimeMillis = System.currentTimeMillis();

        getAutofillManagerWrapper().notifyNewSessionStarted(hasServerPrediction);
    }

    /**
     * Attempts to show a bottom sheet if the Android version is U+ and there has been a prefill
     * request for the form in mRequest.
     *
     * @param focus the index of the focused field in mRequest.
     * @return whether the bottom sheet was shown.
     */
    boolean maybeShowBottomSheet(int focus) {
        if (Build.VERSION.SDK_INT < VERSION_CODES.UPSIDE_DOWN_CAKE) return false;
        if (mPrefillRequest == null
                || mPrefillRequest.getForm().mSessionId != mRequest.getForm().mSessionId) {
            return false;
        }

        boolean bottomSheetShown = showAutofillDialog(mContainerView, focus);
        if (mNativeAutofillProvider != 0) {
            AutofillProviderJni.get()
                    .onShowBottomSheetResult(
                            mNativeAutofillProvider,
                            bottomSheetShown,
                            mStructureProvidedForPrefillRequest);
        }
        return bottomSheetShown;
    }

    /**
     * Invoked when form field's value is changed.
     *
     * @param index index of field in current form.
     * @param x the boundary of focus field.
     * @param y the boundary of focus field.
     * @param width the boundary of focus field.
     * @param height the boundary of focus field.
     */
    @CalledByNative
    public void onFormFieldDidChange(int index, float x, float y, float width, float height) {
        // Check index inside short value?
        if (mRequest == null) return;

        short shortIndex = (short) index;
        FocusField focusField = mRequest.getFocusField();
        if (focusField == null || shortIndex != focusField.fieldIndex) {
            if (!AndroidAutofillFeatures.ANDROID_AUTOFILL_FIELDS_UPDATED_ON_SELECT.isEnabled()
                    || focusField == null) {
                onFocusChangedImpl(
                        true, index, x, y, width, height, /* causedByValueChange= */ true);
            }
        } else {
            // Currently there is no api to notify both value and position
            // change, before the API is available, we still need to call
            // notifyVirtualViewEntered() to tell current coordinates because
            // the position could be changed.
            Rect absBound = transformToWindowBounds(new RectF(x, y, x + width, y + height));
            if (!focusField.absBound.equals(absBound)) {
                notifyVirtualViewExited(mContainerView, index);
                notifyVirtualViewEntered(mContainerView, index, absBound);
                // Update focus field position.
                mRequest.setFocusField(new FocusField(focusField.fieldIndex, absBound));
            }
        }
        notifyVirtualValueChanged(index, /* forceNotify= */ false);
        mAutofillUMA.onUserChangeFieldValue(
                mRequest.getField(shortIndex).hasPreviouslyAutofilled());
    }

    /**
     * Invoked by the native counterpart when one or more fields have changed their visibility. The
     * (Java) fields' visibility state has at that point already been updated by direct calls from
     * native to the fields.
     *
     * @param indices the indices of the fields with visibility changes.
     */
    @CalledByNative
    private void onFormFieldVisibilitiesDidChange(int[] indices) {
        if (mRequest == null || indices.length == 0) return;

        mAutofillUMA.onFieldChangedVisibility();

        for (int index : indices) {
            notifyVirtualViewVisibilityChanged(
                    index, mRequest.getField((short) index).getFocusable());
        }
    }

    // Add a specific method in order to mock it in test.
    protected void initializeNativeAutofillProvider(WebContents webContents) {
        AutofillProviderJni.get().init(this, webContents);
    }

    private boolean isDatalistField(int index) {
        assert index <= Short.MAX_VALUE;
        FormFieldData field = mRequest.getField((short) index);
        return field.mControlType == FormFieldData.ControlType.DATALIST;
    }

    // `ValueChanged`, `ViewVisibilityChanged`, `ViewEntered`, and `ViewExited`
    // events are not communicated to the Android Autofill service if the focused element is a
    // datalist. This avoids UI conflicts between the datalist popup (shown by WebView) and the
    // Android Autofill UI (shown by Android).
    // On submit and on autofill a `ValueChanged` event is still sent to the Android Autofill
    // service.
    private void notifyVirtualValueChanged(int index, boolean forceNotify) {
        if (!forceNotify && isDatalistField(index)) return;
        AutofillValue autofillValue = mRequest.getFieldNewValue(index);
        if (autofillValue == null) return;
        getAutofillManagerWrapper()
                .notifyVirtualValueChanged(
                        mContainerView, mRequest.getFieldVirtualId((short) index), autofillValue);
    }

    private void notifyVirtualViewVisibilityChanged(int index, boolean isVisible) {
        if (isDatalistField(index)) return;
        getAutofillManagerWrapper()
                .notifyVirtualViewVisibilityChanged(
                        mContainerView, mRequest.getFieldVirtualId((short) index), isVisible);
    }

    @RequiresApi(VERSION_CODES.TIRAMISU)
    private boolean showAutofillDialog(View parent, int index) {
        // Refer to notifyVirtualValueChanged() for the reason of the datalist's special handling.
        if (isDatalistField(index)) return false;

        return getAutofillManagerWrapper()
                .showAutofillDialog(parent, mRequest.getFieldVirtualId((short) index));
    }

    private void notifyVirtualViewEntered(View parent, int index, Rect absBounds) {
        // Refer to notifyVirtualValueChanged() for the reason of the datalist's special handling.
        if (isDatalistField(index)) return;

        @Nullable Rect clampedBounds = clampToVisibleBounds(absBounds);
        if (clampedBounds == null) return;

        getAutofillManagerWrapper()
                .notifyVirtualViewEntered(
                        parent, mRequest.getFieldVirtualId((short) index), clampedBounds);
    }

    private void notifyVirtualViewExited(View parent, int index) {
        // Refer to notifyVirtualValueChanged() for the reason of the datalist's special handling.
        if (isDatalistField(index)) return;
        getAutofillManagerWrapper()
                .notifyVirtualViewExited(parent, mRequest.getFieldVirtualId((short) index));
    }

    /**
     * Invoked when current form will be submitted.
     *
     * @param submissionSource the submission source, could be any member defined in
     *     SubmissionSource.java
     */
    @CalledByNative
    public void onFormSubmitted(int submissionSource) {
        // The changes could be missing, like those made by Javascript, we'd better to notify
        // AutofillManager current values. also see crbug.com/353001 and crbug.com/732856.
        forceNotifyFormValues();
        getAutofillManagerWrapper().commit(submissionSource);
        mRequest = null;
        mAutofillUMA.onFormSubmitted(submissionSource);
    }

    /**
     * Invoked when focus field changed.
     *
     * @param focusOnForm whether focus is still on form.
     * @param focusField the index of field has focus
     * @param x the boundary of focus field.
     * @param y the boundary of focus field.
     * @param width the boundary of focus field.
     * @param height the boundary of focus field.
     */
    @CalledByNative
    public void onFocusChanged(
            boolean focusOnForm, int focusField, float x, float y, float width, float height) {
        onFocusChangedImpl(
                focusOnForm, focusField, x, y, width, height, /* causedByValueChange= */ false);
    }

    @CalledByNative
    public void hideDatalistPopup() {
        if (mDatalistPopup == null) return;

        mDatalistPopup.dismiss();
        mDatalistPopup = null;
        mDatalistSuggestions = null;
        if (mWebContentsAccessibility != null) {
            mWebContentsAccessibility.onAutofillPopupDismissed();
        }
    }

    private void notifyViewExitBeforeDestroyRequest() {
        if (mRequest == null) return;
        FocusField focusField = mRequest.getFocusField();
        if (focusField == null) return;
        notifyVirtualViewExited(mContainerView, focusField.fieldIndex);
        mRequest.setFocusField(null);
    }

    private void onFocusChangedImpl(
            boolean focusOnForm,
            int focusField,
            float x,
            float y,
            float width,
            float height,
            boolean causedByValueChange) {
        // Check focusField inside short value? FocusOnNonFormField is called after form
        // submitted.
        if (mRequest == null) return;
        FocusField prev = mRequest.getFocusField();
        if (focusOnForm) {
            Rect absBound = transformToWindowBounds(new RectF(x, y, x + width, y + height));
            if (prev != null && prev.fieldIndex == focusField && absBound.equals(prev.absBound)) {
                return;
            }

            // The WebView may have moved to another Activity since the session started, e.g.
            // when the app recreates its Activity and keeps the WebView.
            if (!causedByValueChange) maybeRefetchAutofillManager();

            // Notify focus changed.
            if (prev != null) {
                notifyVirtualViewExited(mContainerView, prev.fieldIndex);
            }

            notifyVirtualViewEntered(mContainerView, focusField, absBound);

            if (!causedByValueChange) {
                // The focus field value might not sync with platform's
                // AutofillManager, just notify it value changed.
                notifyVirtualValueChanged(focusField, /* forceNotify= */ false);
                mAutofillTriggeredTimeMillis = System.currentTimeMillis();
            }
            mRequest.setFocusField(new FocusField((short) focusField, absBound));
        } else {
            if (prev == null) return;
            // Notify focus changed.
            notifyVirtualViewExited(mContainerView, prev.fieldIndex);
            mRequest.setFocusField(null);
        }
    }

    @CalledByNative
    protected void showDatalistPopup(
            String[] datalistValues,
            String[] datalistLabels,
            float x,
            float y,
            float width,
            float height,
            boolean isRtl) {
        if (mRequest == null) return;
        showDatalistPopup(
                datalistValues, datalistLabels, new RectF(x, y, x + width, y + height), isRtl);
    }

    /**
     * This method returns a Context that is okay to use for Android Autofill purposes: not garbage
     * collected, not belonging to a destroyed activity, and (typically) an activity context.
     * Otherwise, it returns null. In rare cases of WebView embedders using an Application Context,
     * this will return the context, too. This prevents breaking existing apps.
     *
     * @return a {@link Context} if its neither garbage-collected, nor destroyed.
     */
    private @Nullable Context getContext() {
        Context context = mContextRef.get();
        if (context == null) {
            return null; // Context was garbage collected. Don't proceed.
        }
        Activity activity = ContextUtils.activityFromContext(context);
        if (activity == null) {
            // This may happen today, so keep the existing scenarios working. But technically:
            // 1. WebViews should always be created with an Activity context which is passed here.
            // 2. Chrome should always reset the context to the correct Activity context.
            return context; // May be an application context. Embedders need to fix this then.
        }
        if (activity.isDestroyed()) {
            return null; // Without activity, Autofill UI creation won't work. Stop here.
        }
        return context; // This must be a NonNull activity context now.
    }

    /**
     * Returns the {@link AutofillManagerWrapper} object if initialized and creates it otherwise. Do
     * not access the object directly as it may not be initialized.
     *
     * @return The wrapper object. It may be null if the context is not available (yet or anymore).
     */
    @VisibleForTesting
    AutofillManagerWrapper getAutofillManagerWrapper() {
        if (mAutofillManager == null) {
            initializeFrameworkWrapper();
        }
        return mAutofillManager;
    }

    private void maybeRefetchAutofillManager() {
        if (mAutofillManager == null) return;
        Context context = getContext();
        if (!mAutofillManager.canRefetch(context)) return;
        // Check the feature only when a refetch is possible, so that only the affected WebViews
        // are enrolled in the experiment.
        if (!AndroidAutofillFeatures.ANDROID_AUTOFILL_REFETCH_MANAGER_IF_DISABLED.isEnabled()) {
            return;
        }
        if (mAutofillManager.refetch(context) && mAutofillUMA != null) {
            mAutofillUMA.setCurrentProvider(
                    mAutofillManager.isAwGCurrentAutofillService(),
                    mAutofillManager.getPackageName());
        }
    }

    /**
     * Displays the simplest popup for the datalist. This is same as WebView's datalist popup in
     * Android pre-o. No suggestion from the autofill service will be presented, No advance features
     * of AutofillPopup are used. Does nothing if {@code bounds} lie entirely outside the container
     * view's visible area.
     */
    private void showDatalistPopup(
            String[] datalistValues, String[] datalistLabels, RectF bounds, boolean isRtl) {
        // Suppress the popup if the field is entirely outside the visible bounds of the container
        // view; renderer-supplied bounds could otherwise place the dropdown over browser or
        // embedder UI (crbug.com/562236428). We clamp the anchor bounds themselves rather than
        // FocusField.absBound.
        @Nullable Rect clampedBounds = clampToVisibleBounds(transformToWindowBounds(bounds));
        if (AndroidAutofillFeatures.ANDROID_AUTOFILL_SUPPRESS_OFFSCREEN_DATALIST.isEnabled()
                && (clampedBounds == null || clampedBounds.isEmpty())) {
            hideDatalistPopup();
            return;
        }
        mDatalistSuggestions = new AutofillDropdownItem[datalistValues.length];
        for (int i = 0; i < mDatalistSuggestions.length; i++) {
            mDatalistSuggestions[i] =
                    new AutofillDropdownItem(datalistValues[i], datalistLabels[i]);
        }
        if (mWebContentsAccessibility == null) {
            mWebContentsAccessibility = WebContentsAccessibility.fromWebContents(mWebContents);
        }
        if (mDatalistPopup == null) {
            final @Nullable Context context = getContext();
            if (ContextUtils.activityFromContext(context) == null) return;
            ViewAndroidDelegate delegate = mWebContents.getViewAndroidDelegate();
            if (mAnchorView == null) mAnchorView = delegate.acquireView();
            setAnchorViewRect(bounds);
            try (StrictModeContext ignored = StrictModeContext.allowDiskReads()) {
                mDatalistPopup =
                        new AutofillPopup(
                                context,
                                mAnchorView,
                                new AutofillDelegate() {
                                    @Override
                                    public void dismissed() {
                                        onDatalistPopupDismissed();
                                    }

                                    @Override
                                    public void suggestionAccepted(int listIndex) {
                                        onSuggestionAccepted(
                                                mDatalistSuggestions[listIndex].getLabel());
                                    }

                                    @Override
                                    public void deleteSuggestion(int listIndex) {}

                                    @Override
                                    public void accessibilityFocusCleared() {
                                        mWebContentsAccessibility
                                                .onAutofillPopupAccessibilityFocusCleared();
                                    }
                                });
            } catch (RuntimeException e) {
                // Deliberately swallowing exception because bad framework implementation can
                // throw exceptions in ListPopupWindow constructor.
                onDatalistPopupDismissed();
                return;
            }
        }
        mDatalistPopup.filterAndShow(mDatalistSuggestions, isRtl);
        if (mWebContentsAccessibility != null) {
            mWebContentsAccessibility.onAutofillPopupDisplayed(mDatalistPopup.getListView());
        }
    }

    private void onDatalistPopupDismissed() {
        ViewAndroidDelegate delegate = mWebContents.getViewAndroidDelegate();
        if (delegate != null) delegate.removeView(mAnchorView);
        mAnchorView = null;
    }

    private void onSuggestionAccepted(String value) {
        if (mNativeAutofillProvider != 0) {
            acceptDataListSuggestion(mNativeAutofillProvider, value);
        }
        hideDatalistPopup();
    }

    private void setAnchorViewRect(RectF rect) {
        if (mNativeAutofillProvider != 0) {
            setAnchorViewRect(mNativeAutofillProvider, mAnchorView, rect);
        }
    }

    @CalledByNative
    protected void setNativeAutofillProvider(long nativeAutofillProvider) {
        if (nativeAutofillProvider == mNativeAutofillProvider) return;
        // Setting the mNativeAutofillProvider to 0 may occur as a
        // result of WebView.destroy, or because a WebView has been
        // gc'ed. In the former case we can go ahead and clean up the
        // frameworks autofill manager, but in the latter case the
        // binder connection has already been dropped in a framework
        // finalizer, and so the methods we call will throw. It's not
        // possible to know which case we're in, so just catch the exception
        // in AutofillManagerWrapper.destroy().
        if (mNativeAutofillProvider != 0) {
            // Session IDs are minted per native `AndroidAutofillProvider` starting at 1. Cancel the
            // framework session and clear `mPrefillRequest` when detaching so a replacement native
            // provider cannot collide with session IDs from the previous one.
            cancelSession();
            reset();
        }
        mNativeAutofillProvider = nativeAutofillProvider;
    }

    private void detachFromJavaAutofillProvider() {
        if (mNativeAutofillProvider == 0) return;
        // Makes sure this is the last call to mNativeAutofillProvider.
        long nativeAutofillProvider = mNativeAutofillProvider;
        mNativeAutofillProvider = 0;
        AutofillProviderJni.get().detachFromJavaAutofillProvider(nativeAutofillProvider);
    }

    public void setWebContents(WebContents webContents) {
        if (webContents == mWebContents) return;
        if (mAutofillUMA != null) mAutofillUMA.recordSession();
        if (mWebContents != null) {
            // Re-binding to a new `WebContents` creates a new native `AndroidAutofillProvider`
            // whose session ID counter restarts at 1. Cancel the ongoing framework session and
            // clear `mPrefillRequest` so the new `WebContents` cannot reuse cached responses from
            // the previous one.
            cancelSession();
            reset();
        }
        mWebContents = webContents;
        detachFromJavaAutofillProvider();
        if (mWebContents != null) {
            initializeNativeAutofillProvider(webContents);
        }
    }

    @CalledByNative
    protected void onDidAutofillForm() {
        // The changes were caused by the autofill service autofill form,
        // notified it about the result.
        forceNotifyFormValues();
    }

    @CalledByNative
    private void onServerPredictionsAvailable() {
        if (mRequest == null) return;
        mRequest.onServerPredictionsAvailable();
        getAutofillManagerWrapper().onServerPredictionsAvailable();
        mAutofillUMA.onServerTypeAvailable(mRequest.getForm(), /* afterSessionStarted= */ true);
    }

    private void forceNotifyFormValues() {
        if (mRequest == null) return;
        for (int i = 0; i < mRequest.getFieldCount(); ++i) {
            notifyVirtualValueChanged(i, /* forceNotify= */ true);
        }
    }

    public AutofillPopup getDatalistPopupForTesting() {
        return mDatalistPopup;
    }

    void setDatalistPopupForTesting(AutofillPopup datalistPopup) {
        mDatalistPopup = datalistPopup;
    }

    private int getToolbarOffset() {
        return mWebContents != null
                ? RenderCoordinates.fromWebContents(mWebContents).getContentOffsetTopPixInt()
                : 0;
    }

    private int getBottomToolbarOffset() {
        return mWebContents != null
                ? RenderCoordinates.fromWebContents(mWebContents).getContentOffsetBottomPixInt()
                : 0;
    }

    private int[] getWebContentScreenLocation() {
        int[] location = new int[2];
        mContainerView.getLocationOnScreen(location);
        location[1] += getToolbarOffset();
        return location;
    }

    /**
     * Calculates the visible bounds of the container view in screen coordinates.
     *
     * @return a {@link Rect} representing the visible area of the container in screen coordinates,
     *     or an empty {@link Rect} if the container is not visible.
     */
    private Rect getContainerVisibleScreenBounds() {
        Rect rect = new Rect();
        if (!mContainerView.getGlobalVisibleRect(rect)) {
            return new Rect();
        }
        int[] windowLocation = new int[2];
        mContainerView.getLocationInWindow(windowLocation);
        int[] screenLocation = new int[2];
        mContainerView.getLocationOnScreen(screenLocation);
        int offsetX = screenLocation[0] - windowLocation[0];
        int offsetY = screenLocation[1] - windowLocation[1];
        // Translate the rect from window coordinates to screen coordinates.
        rect.offset(offsetX, offsetY);
        // Browser controls (e.g. top/bottom omnibox toolbars in Chrome) sit on top of
        // `mContainerView`, obscuring its top and/or bottom edges. Exclude both obscured areas
        // from the visible bounds.
        rect.top += getToolbarOffset();
        rect.bottom -= getBottomToolbarOffset();
        if (rect.isEmpty()) {
            return new Rect();
        }
        return rect;
    }

    /**
     * Clamps the given absolute bounds to the visible screen bounds of the container view.
     *
     * <p>Calculates the intersection of {@code absBounds} with the visible area of {@code
     * mContainerView}. If {@code absBounds} is empty or lies entirely outside the visible area,
     * returns {@code null}.
     *
     * <p>This method returns new coordinates and does not mutate the input.
     *
     * @param absBounds the absolute bounds in screen coordinates to clamp.
     * @return coordinates representing the clamped bounds, or {@code null} if the bounds are empty
     *     or do not intersect with the container's visible area.
     */
    private @Nullable Rect clampToVisibleBounds(Rect absBounds) {
        if (absBounds.isEmpty()) {
            return null;
        }
        Rect visibleBounds = getContainerVisibleScreenBounds();
        if (visibleBounds.isEmpty()) {
            return null;
        }

        Rect clampedBounds = new Rect(absBounds);
        return clampedBounds.intersect(visibleBounds) ? clampedBounds : null;
    }

    private float getDipScale() {
        WindowAndroid windowAndroid =
                mWebContents != null ? mWebContents.getTopLevelNativeWindow() : null;
        if (windowAndroid != null) {
            return windowAndroid.getDisplay().getDipScale();
        }
        return mContainerView.getResources().getDisplayMetrics().density;
    }

    /**
     * Transforms the given bounds from web viewport coordinates (in DP) to absolute screen
     * coordinates (in physical pixels).
     *
     * <p>This method accounts for the device's DIP scale and offsets the Y coordinate to account
     * for the space occupied by the browser controls (e.g., the top omnibox toolbar in Chrome).
     *
     * @param rect the bounds in web viewport DP coordinates to transform.
     * @return the transformed bounds in absolute screen physical pixels.
     */
    @VisibleForTesting
    Rect transformToWindowBounds(RectF rect) {
        // Convert bounds to device pixel.
        // Refer to crbug.com/1085294 for the reason for the Y offset.
        float dipScale = getDipScale();
        RectF bounds = new RectF(rect);
        Matrix matrix = new Matrix();
        matrix.setScale(dipScale, dipScale);
        int[] location = getWebContentScreenLocation();
        matrix.postTranslate(location[0], location[1]);
        matrix.mapRect(bounds);
        return new Rect(
                (int) bounds.left, (int) bounds.top, (int) bounds.right, (int) bounds.bottom);
    }

    /**
     * Transform FormFieldData's bounds to ContainView's coordinates and update the bounds with the
     * transformed one.
     *
     * @param formData the form need to be transformed.
     */
    @VisibleForTesting
    public void transformFormFieldToContainViewCoordinates(FormData formData) {
        float dipScale = getDipScale();
        Matrix matrix = new Matrix();
        matrix.setScale(dipScale, dipScale);
        matrix.postTranslate(mContainerView.getScrollX(), mContainerView.getScrollY());

        for (FormFieldData field : formData.mFields) {
            RectF bounds = new RectF();
            matrix.mapRect(bounds, field.getBounds());
            field.setBoundsInContainerViewCoordinates(bounds);
        }
    }

    private void autofill(long nativeAutofillProvider) {
        if (nativeAutofillProvider != 0) {
            AutofillProviderJni.get().onAutofillAvailable(nativeAutofillProvider);
        }
    }

    private void acceptDataListSuggestion(long nativeAutofillProvider, String value) {
        if (nativeAutofillProvider != 0) {
            AutofillProviderJni.get().onAcceptDataListSuggestion(nativeAutofillProvider, value);
        }
    }

    private void setAnchorViewRect(long nativeAutofillProvider, View anchorView, RectF rect) {
        if (nativeAutofillProvider != 0) {
            AutofillProviderJni.get()
                    .setAnchorViewRect(
                            nativeAutofillProvider,
                            anchorView,
                            rect.left,
                            rect.top,
                            rect.width(),
                            rect.height());
        }
    }

    @CalledByNative
    public void cancelSession() {
        hideDatalistPopup();
        getAutofillManagerWrapper().cancel();
        mPrefillRequest = null;
        mRequest = null;
    }

    @CalledByNative
    public void reset() {
        hideDatalistPopup();
        mPrefillRequest = null;
        mRequest = null;
    }

    /**
     * Returns whether Android Autofill is known to be disabled. Doesn't create the framework
     * wrapper, so this returns false if it hasn't been created yet.
     */
    @CalledByNative
    public boolean isAutofillDisabled() {
        // Native calls this when a new page loads and skips the page's metrics if Autofill is
        // disabled. Refetch first in case the app has moved the WebView to an Activity.
        maybeRefetchAutofillManager();
        return mAutofillManager != null && mAutofillManager.isDisabled();
    }

    @NativeMethods
    @VisibleForTesting
    public interface Natives {
        void init(AutofillProvider caller, WebContents webContents);

        void detachFromJavaAutofillProvider(long nativeAndroidAutofillProviderBridgeImpl);

        boolean hasPasskeyRequest(long nativeAndroidAutofillProviderBridgeImpl);

        void onAutofillAvailable(long nativeAndroidAutofillProviderBridgeImpl);

        void onAcceptDataListSuggestion(
                long nativeAndroidAutofillProviderBridgeImpl,
                @JniType("std::u16string") String value);

        void setAnchorViewRect(
                long nativeAndroidAutofillProviderBridgeImpl,
                View anchorView,
                float x,
                float y,
                float width,
                float height);

        void onShowBottomSheetResult(
                long nativeAndroidAutofillProviderBridgeImpl,
                boolean isShown,
                boolean providedAutofillStructure);

        void onDidShowSuggestions(long nativeAndroidAutofillProviderBridgeImpl);

        void onTriggerPasskeyRequest(long nativeAndroidAutofillProviderBridgeImpl);

        void onSessionEndedByContextSwitch(long nativeAndroidAutofillProviderBridgeImpl);
    }
}
