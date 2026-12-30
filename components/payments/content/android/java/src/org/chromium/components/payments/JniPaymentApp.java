// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.payments;

import static java.util.Collections.unmodifiableList;

import android.graphics.Bitmap;
import android.graphics.drawable.BitmapDrawable;
import android.os.Handler;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.payments.mojom.PaymentDetailsModifier;
import org.chromium.payments.mojom.PaymentEventResponseType;
import org.chromium.payments.mojom.PaymentItem;
import org.chromium.payments.mojom.PaymentMethodData;
import org.chromium.payments.mojom.PaymentOptions;
import org.chromium.payments.mojom.PaymentRequestDetailsUpdate;
import org.chromium.payments.mojom.PaymentResponse;
import org.chromium.payments.mojom.PaymentShippingOption;

import java.nio.ByteBuffer;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.Set;

/** Wrapper around a C++ payment app. */
@JNINamespace("payments")
@NullMarked
public class JniPaymentApp extends PaymentApp {
    private final Handler mHandler = new Handler();
    private final @PaymentAppType int mPaymentAppType;

    // The Java object owns the C++ payment app and frees it in dismissInstrument().
    private long mNativeObject;

    private @Nullable AbortCallback mAbortCallback;
    private @Nullable InstrumentDetailsCallback mInvokeCallback;
    private final List<PaymentEntityLogoImpl> mPaymentEntitiesLogos;

    @CalledByNative
    private JniPaymentApp(
            @JniType("std::string") String id,
            @JniType("std::u16string") String label,
            @JniType("std::u16string") String sublabel,
            @JniType("const SkBitmap*") @Nullable final Bitmap icon,
            @PaymentAppType int paymentAppType,
            long nativeObject,
            @JniType("std::vector<PaymentApp::PaymentEntityLogo*>")
                    List<PaymentEntityLogoImpl> paymentEntitiesLogos) {
        super(id, label, sublabel, new BitmapDrawable(icon));
        mPaymentAppType = paymentAppType;
        mNativeObject = nativeObject;
        mPaymentEntitiesLogos = paymentEntitiesLogos;
    }

    public static class PaymentEntityLogoImpl implements PaymentApp.PaymentEntityLogo {
        private final String mLabel;
        private final Bitmap mIcon;

        @CalledByNative
        PaymentEntityLogoImpl(
                @JniType("std::u16string") String label, @JniType("const SkBitmap*") Bitmap icon) {
            mLabel = label;
            mIcon = icon;
        }

        @Override
        public String getLabel() {
            return mLabel;
        }

        @Override
        public Bitmap getIcon() {
            return mIcon;
        }
    }

    @CalledByNative
    public void onAbortResult(boolean aborted) {
        mHandler.post(
                () -> {
                    if (mAbortCallback == null) return;
                    mAbortCallback.onInstrumentAbortResult(aborted);
                    mAbortCallback = null;
                });
    }

    @CalledByNative
    public void onInvokeResult(
            @JniType("std::string") String methodName,
            @JniType("std::string") String stringifiedDetails,
            PayerData payerData) {
        mHandler.post(
                () -> {
                    if (mInvokeCallback == null) return;
                    mInvokeCallback.onInstrumentDetailsReady(
                            methodName, stringifiedDetails, payerData);
                    mInvokeCallback = null;
                });
    }

    @CalledByNative
    public void onInvokeError(
            @PaymentEventResponseType.EnumType int error,
            @JniType("std::string") String errorMessage) {
        mHandler.post(
                () -> {
                    if (mInvokeCallback == null) return;
                    mInvokeCallback.onInstrumentDetailsError(error, errorMessage);
                    mInvokeCallback = null;
                });
    }

    @CalledByNative
    private static PayerData createPayerData(
            @JniType("std::string") String payerName,
            @JniType("std::string") String payerPhone,
            @JniType("std::string") String payerEmail,
            Address shippingAddress,
            @JniType("std::string") String selectedShippingOptionId) {
        return new PayerData(
                payerName, payerPhone, payerEmail, shippingAddress, selectedShippingOptionId);
    }

    @CalledByNative
    private static Address createShippingAddress(
            @JniType("std::string") String country,
            @JniType("std::vector<std::string>") String[] addressLine,
            @JniType("std::string") String region,
            @JniType("std::string") String city,
            @JniType("std::string") String dependentLocality,
            @JniType("std::string") String postalCode,
            @JniType("std::string") String sortingCode,
            @JniType("std::string") String organization,
            @JniType("std::string") String recipient,
            @JniType("std::string") String phone) {
        return new Address(
                country,
                addressLine,
                region,
                city,
                dependentLocality,
                postalCode,
                sortingCode,
                organization,
                recipient,
                phone);
    }

    @Override
    public Set<String> getInstrumentMethodNames() {
        return new HashSet<>(JniPaymentAppJni.get().getInstrumentMethodNames(mNativeObject));
    }

    @Override
    public boolean isValidForPaymentMethodData(String method, @Nullable PaymentMethodData data) {
        return JniPaymentAppJni.get()
                .isValidForPaymentMethodData(
                        mNativeObject, method, data != null ? data.serialize() : null);
    }

    @Override
    public boolean handlesShippingAddress() {
        return JniPaymentAppJni.get().handlesShippingAddress(mNativeObject);
    }

    @Override
    public boolean handlesPayerName() {
        return JniPaymentAppJni.get().handlesPayerName(mNativeObject);
    }

    @Override
    public boolean handlesPayerEmail() {
        return JniPaymentAppJni.get().handlesPayerEmail(mNativeObject);
    }

    @Override
    public boolean handlesPayerPhone() {
        return JniPaymentAppJni.get().handlesPayerPhone(mNativeObject);
    }

    @Override
    public boolean hasEnrolledInstrument() {
        return JniPaymentAppJni.get().hasEnrolledInstrument(mNativeObject);
    }

    @Override
    public boolean canPreselect() {
        return JniPaymentAppJni.get().canPreselect(mNativeObject);
    }

    @Override
    public PaymentItem getTotalForSpc() {
        byte[] byteResult = JniPaymentAppJni.get().getTotalForSpc(mNativeObject);
        Objects.requireNonNull(byteResult, "The secure payment app must provide the total.");
        return PaymentItem.deserialize(ByteBuffer.wrap(byteResult));
    }

    @Override
    public void invokePaymentApp(
            String id,
            String merchantName,
            String origin,
            String iframeOrigin,
            byte @Nullable [][] certificateChain,
            Map<String, PaymentMethodData> methodDataMap,
            PaymentItem total,
            List<PaymentItem> displayItems,
            Map<String, PaymentDetailsModifier> modifiers,
            PaymentOptions paymentOptions,
            List<PaymentShippingOption> shippingOptions,
            InstrumentDetailsCallback callback) {
        mInvokeCallback = callback;
        JniPaymentAppJni.get().invokePaymentApp(mNativeObject, /* callback= */ this);
    }

    @Override
    public void updateWith(PaymentRequestDetailsUpdate response) {
        JniPaymentAppJni.get().updateWith(mNativeObject, response.serialize());
    }

    @Override
    public void onPaymentDetailsNotUpdated() {
        JniPaymentAppJni.get().onPaymentDetailsNotUpdated(mNativeObject);
    }

    @Override
    public boolean isWaitingForPaymentDetailsUpdate() {
        return JniPaymentAppJni.get().isWaitingForPaymentDetailsUpdate(mNativeObject);
    }

    @Override
    public void abortPaymentApp(AbortCallback callback) {
        mAbortCallback = callback;
        JniPaymentAppJni.get().abortPaymentApp(mNativeObject, this);
    }

    @Override
    public @Nullable String getApplicationIdentifierToHide() {
        return JniPaymentAppJni.get().getApplicationIdentifierToHide(mNativeObject);
    }

    @Override
    public @Nullable Set<String> getApplicationIdentifiersThatHideThisApp() {
        return new HashSet<>(
                JniPaymentAppJni.get().getApplicationIdentifiersThatHideThisApp(mNativeObject));
    }

    @Override
    public long getUkmSourceId() {
        return JniPaymentAppJni.get().getUkmSourceId(mNativeObject);
    }

    @Override
    public void setPaymentHandlerHost(PaymentHandlerHost host) {
        JniPaymentAppJni.get().setPaymentHandlerHost(mNativeObject, host);
    }

    @Override
    public void dismissInstrument() {
        if (mNativeObject == 0) return;
        JniPaymentAppJni.get().freeNativeObjectSoon(mNativeObject);
        mNativeObject = 0;
    }

    // TODO(crbug.com/40286193): Use an explicit destroy() method.
    @SuppressWarnings("Finalize")
    @Override
    public void finalize() throws Throwable {
        dismissInstrument();
        super.finalize();
    }

    @Override
    public @PaymentAppType int getPaymentAppType() {
        return mPaymentAppType;
    }

    @Override
    public PaymentResponse setAppSpecificResponseFields(PaymentResponse response) {
        byte[] byteResult =
                JniPaymentAppJni.get()
                        .setAppSpecificResponseFields(mNativeObject, response.serialize());
        return PaymentResponse.deserialize(ByteBuffer.wrap(byteResult));
    }

    @Override
    public List<PaymentEntityLogo> getPaymentEntitiesLogos() {
        return unmodifiableList(mPaymentEntitiesLogos);
    }

    @NativeMethods
    interface Natives {
        @JniType("std::set<std::string>")
        List<String> getInstrumentMethodNames(long nativeJniPaymentApp);

        boolean isValidForPaymentMethodData(
                long nativeJniPaymentApp,
                @JniType("std::string") String method,
                @Nullable ByteBuffer dataByteBuffer);

        boolean handlesShippingAddress(long nativeJniPaymentApp);

        boolean handlesPayerName(long nativeJniPaymentApp);

        boolean handlesPayerEmail(long nativeJniPaymentApp);

        boolean handlesPayerPhone(long nativeJniPaymentApp);

        boolean hasEnrolledInstrument(long nativeJniPaymentApp);

        boolean canPreselect(long nativeJniPaymentApp);

        @JniType("std::vector<uint8_t>")
        byte[] getTotalForSpc(long nativeJniPaymentApp);

        void invokePaymentApp(long nativeJniPaymentApp, JniPaymentApp callback);

        void updateWith(long nativeJniPaymentApp, ByteBuffer responseByteBuffer);

        void onPaymentDetailsNotUpdated(long nativeJniPaymentApp);

        boolean isWaitingForPaymentDetailsUpdate(long nativeJniPaymentApp);

        void abortPaymentApp(long nativeJniPaymentApp, JniPaymentApp callback);

        @JniType("std::string")
        String getApplicationIdentifierToHide(long nativeJniPaymentApp);

        @JniType("std::set<std::string>")
        List<String> getApplicationIdentifiersThatHideThisApp(long nativeJniPaymentApp);

        long getUkmSourceId(long nativeJniPaymentApp);

        void setPaymentHandlerHost(long nativeJniPaymentApp, PaymentHandlerHost paymentHandlerHost);

        void freeNativeObjectSoon(long nativeJniPaymentApp);

        @JniType("std::vector<uint8_t>")
        byte[] setAppSpecificResponseFields(long nativeJniPaymentApp, ByteBuffer paymentResponse);
    }
}
