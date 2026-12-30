// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.autofill;

import android.graphics.RectF;
import android.view.autofill.AutofillId;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.List;

/** The wrap class of native autofill::FormFieldDataAndroid. */
@JNINamespace("autofill")
@NullMarked
public class FormFieldData {
    /**
     * Define the control types supported by android.view.autofill.AutofillValue.
     *
     * <p>Android doesn't have DATALIST control, it is sent to the Autofill service as
     * View.AUTOFILL_TYPE_TEXT with AutofillOptions.
     */
    @IntDef({ControlType.TEXT, ControlType.TOGGLE, ControlType.LIST, ControlType.DATALIST})
    @Retention(RetentionPolicy.SOURCE)
    public @interface ControlType {
        int TEXT = 0;
        int TOGGLE = 1;
        int LIST = 2;
        int DATALIST = 3;
    }

    public final String mLabel;
    public final String mName;
    public final String mAutocompleteAttr;
    public final boolean mShouldAutocomplete;
    public final String mPlaceholder;
    public final String mType;
    public final String mId;
    public final List<SelectOption> mOptions;
    public final @ControlType int mControlType;
    public final int mMaxLength;
    public final String mHeuristicType;
    public final List<SelectOption> mDatalistOptions;
    public final String mOrigin;

    // The bounds in the viewport's coordinates
    private final RectF mBounds;
    // The bounds in the container view's coordinates.
    private @Nullable RectF mBoundsInContainerViewCoordinates;

    private static final int INVALID_LIST_INDEX = -1;

    private String mValue;
    private boolean mFocusable;
    private final boolean mVisible;
    // Whether this field was classified as a state or country field when this Java peer was
    // created; frozen per FormFieldData instance so ViewStructure population and autofill() on the
    // same request agree.
    private final boolean mIsStateOrCountryField;
    // Indicates whether mValue is autofilled.
    private boolean mAutofilled;
    // Raw list index last filled by the autofill service, used to echo back the same index while
    // the field remains autofilled with that option.
    private int mAutofilledListIndex = INVALID_LIST_INDEX;
    // Indicates whether this fields was autofilled, but changed by user.
    private boolean mPreviouslyAutofilled;

    // Provides the field type along with mHeuristicType, but could be changed
    // after the object instantiated.
    private String mServerType;
    private String mOverallType;
    private String @Nullable [] mServerPredictions;
    private @Nullable AutofillId mAutofillId;

    private FormFieldData(
            String name,
            String label,
            String value,
            String autocompleteAttr,
            boolean shouldAutocomplete,
            String placeholder,
            String type,
            String id,
            List<SelectOption> options,
            int maxLength,
            String heuristicType,
            String serverType,
            String overallType,
            String @Nullable [] serverPredictions,
            float left,
            float top,
            float right,
            float bottom,
            List<SelectOption> datalistOptions,
            boolean focusable,
            boolean visible,
            boolean isAutofilled,
            boolean isStateOrCountryField,
            String origin) {
        mName = name;
        mLabel = label;
        mValue = value;
        mAutocompleteAttr = autocompleteAttr;
        mShouldAutocomplete = shouldAutocomplete;
        mPlaceholder = placeholder;
        mType = type;
        mId = id;
        mOptions = options;
        mDatalistOptions = datalistOptions;
        mOrigin = origin;
        if (!mOptions.isEmpty()) {
            mControlType = ControlType.LIST;
        } else if (!mDatalistOptions.isEmpty()) {
            mControlType = ControlType.DATALIST;
        } else {
            mControlType = ControlType.TEXT;
        }
        mMaxLength = maxLength;
        mHeuristicType = heuristicType;
        mServerType = serverType;
        mServerPredictions = serverPredictions;
        mOverallType = overallType;
        mBounds = new RectF(left, top, right, bottom);
        mFocusable = focusable;
        mVisible = visible;
        mAutofilled = isAutofilled;
        mIsStateOrCountryField = isStateOrCountryField;
    }

    public @ControlType int getControlType() {
        return mControlType;
    }

    public RectF getBounds() {
        return mBounds;
    }

    public void setBoundsInContainerViewCoordinates(RectF bounds) {
        mBoundsInContainerViewCoordinates = bounds;
    }

    public RectF getBoundsInContainerViewCoordinates() {
        assert mBoundsInContainerViewCoordinates != null;
        return mBoundsInContainerViewCoordinates;
    }

    /**
     * @return value of field.
     */
    @CalledByNative
    public @JniType("std::u16string") String getValue() {
        return mValue;
    }

    public void setAutofillValue(String value) {
        mValue = value;
        mAutofilledListIndex = INVALID_LIST_INDEX;
        updateAutofillState(true);
    }

    public void setAutofillListValue(String value, int listIndex) {
        mValue = value;
        mAutofilledListIndex = listIndex;
        updateAutofillState(true);
    }

    public int getAutofilledListIndex() {
        return mAutofilled ? mAutofilledListIndex : INVALID_LIST_INDEX;
    }

    @CalledByNative
    @VisibleForTesting
    void updateValue(@JniType("std::u16string_view") String value) {
        mValue = value;
        mAutofilledListIndex = INVALID_LIST_INDEX;
        updateAutofillState(false);
    }

    public boolean getFocusable() {
        return mFocusable;
    }

    @CalledByNative
    private void updateFocusable(boolean focusable) {
        mFocusable = focusable;
    }

    public boolean getVisible() {
        return mVisible;
    }

    public boolean isStateOrCountryField() {
        return mIsStateOrCountryField;
    }

    @CalledByNative
    private void updateFieldTypes(
            @JniType("std::string_view") String serverType,
            @JniType("std::string") String overallType,
            @JniType("std::optional<std::vector<std::string_view>>")
                    String @Nullable [] serverPredictions) {
        mServerType = serverType;
        mOverallType = overallType;
        mServerPredictions = serverPredictions;
    }

    public String getServerType() {
        return mServerType;
    }

    public String getOverallType() {
        return mOverallType;
    }

    public String @Nullable [] getServerPredictions() {
        return mServerPredictions;
    }

    public boolean hasPreviouslyAutofilled() {
        return mPreviouslyAutofilled;
    }

    @CalledByNative
    public boolean isAutofilled() {
        return mAutofilled;
    }

    private void updateAutofillState(boolean autofilled) {
        if (mAutofilled && !autofilled) mPreviouslyAutofilled = true;
        mAutofilled = autofilled;
    }

    public void setAutofillId(AutofillId id) {
        mAutofillId = id;
    }

    public @Nullable AutofillId getAutofillId() {
        return mAutofillId;
    }

    @CalledByNative
    @VisibleForTesting
    public static FormFieldData createFormFieldData(
            @JniType("std::u16string") String name,
            @JniType("std::u16string") String label,
            @JniType("std::u16string") String value,
            @JniType("std::string") String autocompleteAttr,
            boolean shouldAutocomplete,
            @JniType("std::u16string") String placeholder,
            @JniType("std::string_view") String type,
            @JniType("std::u16string") String id,
            @JniType("std::vector<autofill::SelectOption>") List<SelectOption> options,
            int maxLength,
            @JniType("std::string_view") String heuristicType,
            @JniType("std::string_view") String serverType,
            @JniType("std::string") String overallType,
            @JniType("std::optional<std::vector<std::string_view>>")
                    String @Nullable [] serverPredictions,
            float left,
            float top,
            float right,
            float bottom,
            @JniType("std::vector<autofill::SelectOption>") List<SelectOption> datalistOptions,
            boolean focusable,
            boolean visible,
            boolean isAutofilled,
            boolean isStateOrCountryField,
            @JniType("std::string") String origin) {
        return new FormFieldData(
                name,
                label,
                value,
                autocompleteAttr,
                shouldAutocomplete,
                placeholder,
                type,
                id,
                options,
                maxLength,
                heuristicType,
                serverType,
                overallType,
                serverPredictions,
                left,
                top,
                right,
                bottom,
                datalistOptions,
                focusable,
                visible,
                isAutofilled,
                isStateOrCountryField,
                origin);
    }
}
