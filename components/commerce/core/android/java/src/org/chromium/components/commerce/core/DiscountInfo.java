// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.commerce.core;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/** A data container for discount info provided by the shopping service. */
@NullMarked
public final class DiscountInfo {
    @DiscountClusterType public final int clusterType;

    @DiscountType public final int type;

    public final String languageCode;
    public final String descriptionDetail;
    public final @Nullable String termsAndConditions;
    public final String valueInText;
    public final @Nullable String discountCode;
    public final long id;
    public final boolean isMerchantWide;
    public final @Nullable Double expiryTimeSec;
    public final long offerId;

    // Constructor
    @CalledByNative
    public DiscountInfo(
            @DiscountClusterType int clusterType,
            @DiscountType int type,
            @JniType("std::string") String languageCode,
            @JniType("std::string") String descriptionDetail,
            @JniType("std::optional<std::string>") @Nullable String termsAndConditions,
            @JniType("std::string") String valueInText,
            @JniType("std::optional<std::string>") @Nullable String discountCode,
            long id,
            boolean isMerchantWide,
            boolean hasExpiryTime,
            double expiryTimeSec,
            long offerId) {
        this.clusterType = clusterType;
        this.type = type;
        this.languageCode = languageCode;
        this.descriptionDetail = descriptionDetail;
        this.valueInText = valueInText;
        this.termsAndConditions = termsAndConditions;
        this.discountCode = discountCode;
        this.id = id;
        this.isMerchantWide = isMerchantWide;
        this.expiryTimeSec = hasExpiryTime ? expiryTimeSec : null;
        this.offerId = offerId;
    }
}
