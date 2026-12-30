// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.payments;

import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.content_public.browser.WebContents;

import java.util.List;

/** A class used to record journey metrics for the Payment Request feature. */
@JNINamespace("payments")
@NullMarked
public class JourneyLogger {
    /** Pointer to the native implementation. */
    private long mJourneyLoggerAndroid;

    private boolean mHasRecorded;

    /**
     * Creates the journey logger.
     *
     * @param webContents The web contents where PaymentRequest API is invoked. Should not be null.
     */
    public JourneyLogger(WebContents webContents) {
        assert webContents != null;
        assert !webContents.isDestroyed();
        // Note that this pointer could leak the native object. The called must call destroy() to
        // ensure that the native object is destroyed.
        mJourneyLoggerAndroid = JourneyLoggerJni.get().initJourneyLoggerAndroid(webContents);
    }

    /** Will destroy the native object. This class shouldn't be used afterwards. */
    public void destroy() {
        if (mJourneyLoggerAndroid != 0) {
            JourneyLoggerJni.get().destroy(mJourneyLoggerAndroid);
            mJourneyLoggerAndroid = 0;
        }
    }

    /**
     * Sets the number of suggestions shown for the specified section.
     *
     * @param section               The section for which to log.
     * @param number                The number of suggestions.
     * @param hasCompleteSuggestion Whether the section has at least one
     *                              complete suggestion.
     */
    public void setNumberOfSuggestionsShown(
            int section, int number, boolean hasCompleteSuggestion) {
        assert section < Section.MAX;
        JourneyLoggerJni.get()
                .setNumberOfSuggestionsShown(
                        mJourneyLoggerAndroid, section, number, hasCompleteSuggestion);
    }

    /** Records that an Opt Out experience is being offered to the user in the current UI flow. */
    public void setOptOutOffered() {
        JourneyLoggerJni.get().setOptOutOffered(mJourneyLoggerAndroid);
    }

    /** Records that a PaymentRequest.show() was allowed without a user activation. */
    public void setActivationlessShow() {
        JourneyLoggerJni.get().setActivationlessShow(mJourneyLoggerAndroid);
    }

    /**
     * Records that a payment app has been invoked without any payment UI being shown before that.
     */
    public void setSkippedShow() {
        JourneyLoggerJni.get().setSkippedShow(mJourneyLoggerAndroid);
    }

    /** Records that a payment UI has been shown. */
    public void setShown() {
        JourneyLoggerJni.get().setShown(mJourneyLoggerAndroid);
    }

    /** Records that a payment app was invoked. */
    public void setPayClicked() {
        JourneyLoggerJni.get().setPayClicked(mJourneyLoggerAndroid);
    }

    /** Records that PaymentRequest.canMakePayment() was called. */
    public void setCanMakePaymentCalled() {
        JourneyLoggerJni.get().setCanMakePaymentCalled(mJourneyLoggerAndroid);
    }

    /** Records that PaymentRequest.hasEnrolledInstrument() was called. */
    public void setHasEnrolledInstrumentCalled() {
        JourneyLoggerJni.get().setHasEnrolledInstrumentCalled(mJourneyLoggerAndroid);
    }

    /** Records that the PaymentRequest was initiated in a cross-site iframe. */
    public void setInitiatedInCrossSiteIframe() {
        JourneyLoggerJni.get().setInitiatedInCrossSiteIframe(mJourneyLoggerAndroid);
    }

    /**
     * Records the method that has been selected and invoked.
     *
     * @param category The category of the method.
     */
    public void setSelectedMethod(@PaymentMethodCategory int category) {
        JourneyLoggerJni.get().setSelectedMethod(mJourneyLoggerAndroid, category);
    }

    /**
     * Records what user information were requested by the merchant to complete the Payment Request.
     *
     * @param requestShipping Whether the merchant requested a shipping address.
     * @param requestEmail Whether the merchant requested an email address.
     * @param requestPhone Whether the merchant requested a phone number.
     * @param requestName Whether the merchant requests a name.
     */
    public void setRequestedInformation(
            boolean requestShipping,
            boolean requestEmail,
            boolean requestPhone,
            boolean requestName) {
        JourneyLoggerJni.get()
                .setRequestedInformation(
                        mJourneyLoggerAndroid,
                        requestShipping,
                        requestEmail,
                        requestPhone,
                        requestName);
    }

    /**
     * Records what types of payment methods were requested by the merchant in the Payment Request.
     *
     * @param methodTypes The list of types of the payment methods, defined in {@link
     *     PaymentMethodCategories}.
     */
    public void setRequestedPaymentMethods(List<Integer> methodTypes) {
        int[] methods = new int[methodTypes.size()];
        for (int i = 0; i < methodTypes.size(); i++) {
            methods[i] = methodTypes.get(i);
        }
        JourneyLoggerJni.get().setRequestedPaymentMethods(mJourneyLoggerAndroid, methods);
    }

    /**
     * Records that the Payment Request was completed successfully. Also starts the logging of
     * all the journey logger metrics.
     */
    public void setCompleted() {
        assert !mHasRecorded;

        if (!mHasRecorded) {
            mHasRecorded = true;
            JourneyLoggerJni.get().setCompleted(mJourneyLoggerAndroid);
        }
    }

    /**
     * Records that the Payment Request was aborted. This counts as a completion, starting the
     * logging of all the journey metrics.
     *
     * @param reason An int indicating why the payment request was aborted.
     */
    public void setAborted(@AbortReason int reason) {
        assert reason >= 0 && reason < AbortReason.MAX;

        // The abort reasons on Android cascade into each other, so only the first one should be
        // recorded.
        if (!mHasRecorded) {
            mHasRecorded = true;
            JourneyLoggerJni.get().setAborted(mJourneyLoggerAndroid, reason);
        }
    }

    /**
     * Records that the Payment Request was not shown to the user.
     *
     * @param reason The reason the PaymentRequest was not shown.
     */
    public void setNotShown(@NotShownReason int reason) {
        assert reason >= 0 && reason < NotShownReason.MAX;

        if (!mHasRecorded) {
            mHasRecorded = true;
            JourneyLoggerJni.get().setNotShown(mJourneyLoggerAndroid, reason);
        }
    }

    /**
     * Records that the payment request has entered the given checkout step.
     *
     * @param step An int indicating the step to be recorded.
     */
    public void recordCheckoutStep(int step) {
        JourneyLoggerJni.get().recordCheckoutStep(mJourneyLoggerAndroid, step);
    }

    /**
     * Sets the ukm source id of payment app.
     *
     * @param sourceId A long indicating the ukm source id of the invoked payment app.
     */
    public void setPaymentAppUkmSourceId(long sourceId) {
        JourneyLoggerJni.get().setPaymentAppUkmSourceId(mJourneyLoggerAndroid, sourceId);
    }

    @NativeMethods
    interface Natives {
        long initJourneyLoggerAndroid(@JniType("content::WebContents*") WebContents webContents);

        void destroy(long nativeJourneyLoggerAndroid);

        void setNumberOfSuggestionsShown(
                long nativeJourneyLoggerAndroid,
                int section,
                int number,
                boolean hasCompleteSuggestion);

        void setOptOutOffered(long nativeJourneyLoggerAndroid);

        void setActivationlessShow(long nativeJourneyLoggerAndroid);

        void setSkippedShow(long nativeJourneyLoggerAndroid);

        void setShown(long nativeJourneyLoggerAndroid);

        void setPayClicked(long nativeJourneyLoggerAndroid);

        void setCanMakePaymentCalled(long nativeJourneyLoggerAndroid);

        void setHasEnrolledInstrumentCalled(long nativeJourneyLoggerAndroid);

        void setInitiatedInCrossSiteIframe(long nativeJourneyLoggerAndroid);

        void setSelectedMethod(long nativeJourneyLoggerAndroid, int paymentMethodCategory);

        void setRequestedInformation(
                long nativeJourneyLoggerAndroid,
                boolean requestShipping,
                boolean requestEmail,
                boolean requestPhone,
                boolean requestName);

        void setRequestedPaymentMethods(
                long nativeJourneyLoggerAndroid,
                @JniType("std::vector<payments::JourneyLogger::PaymentMethodCategory>")
                        int[] methodTypes);

        void setCompleted(long nativeJourneyLoggerAndroid);

        void setAborted(long nativeJourneyLoggerAndroid, @AbortReason int reason);

        void setNotShown(long nativeJourneyLoggerAndroid, @NotShownReason int reason);

        void recordCheckoutStep(long nativeJourneyLoggerAndroid, int step);

        void setPaymentAppUkmSourceId(long nativeJourneyLoggerAndroid, long sourceId);
    }
}
