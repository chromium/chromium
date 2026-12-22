// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.autofill;

import android.os.Build;
import android.util.SparseArray;
import android.view.autofill.VirtualViewFillInfo;

import androidx.annotation.RequiresApi;

import org.junit.Assert;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.annotation.Config;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;

import java.util.Arrays;
import java.util.Locale;

@RunWith(BaseRobolectricTestRunner.class)
@Config(sdk = Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
@EnableFeatures("AndroidAutofillImprovedVisibilityDetection")
public class PrefillRequestTest {

    @Test
    @RequiresApi(Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    public void testGetHintsReturnsExpectedList() {
        FormFieldDataBuilder field1Builder = new FormFieldDataBuilder();
        String[] firstFieldPredictions = new String[] {"NAME_FIRST", "NAME_LAST"};
        field1Builder.mServerPredictions = firstFieldPredictions;
        FormFieldDataBuilder field2Builder = new FormFieldDataBuilder();
        field2Builder.mServerPredictions = new String[] {};

        FormData formData =
                new FormData(
                        /* sessionId= */ 123,
                        /* name= */ null,
                        /* host= */ null,
                        Arrays.asList(field1Builder.build(), field2Builder.build()));
        PrefillRequest prefillRequest = new PrefillRequest(formData);
        SparseArray<VirtualViewFillInfo> hintResults = prefillRequest.getPrefillHints();
        Assert.assertArrayEquals(
                new String[] {"name_first", "name_last"},
                hintResults.valueAt(0).getAutofillHints());
        Assert.assertArrayEquals(new String[0], hintResults.valueAt(1).getAutofillHints());
    }

    @Test
    @RequiresApi(Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    public void testGetHintsUsesRootLocale() {
        Locale previousLocale = Locale.getDefault();
        Locale.setDefault(Locale.forLanguageTag("tr"));
        try {
            FormFieldDataBuilder fieldBuilder = new FormFieldDataBuilder();
            fieldBuilder.mServerPredictions = new String[] {"EMAIL_ADDRESS", "NAME_FIRST"};

            FormData formData =
                    new FormData(
                            /* sessionId= */ 123,
                            /* name= */ null,
                            /* host= */ null,
                            Arrays.asList(fieldBuilder.build()));
            PrefillRequest prefillRequest = new PrefillRequest(formData);
            SparseArray<VirtualViewFillInfo> hintResults = prefillRequest.getPrefillHints();
            Assert.assertArrayEquals(
                    new String[] {"email_address", "name_first"},
                    hintResults.valueAt(0).getAutofillHints());
        } finally {
            Locale.setDefault(previousLocale);
        }
    }

    @Test
    @RequiresApi(Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    public void testGetHintsFallsBackToLocalAndAutocompleteHints() {
        FormFieldDataBuilder noServerDataField = new FormFieldDataBuilder();
        noServerDataField.mServerPredictions = new String[] {"NO_SERVER_DATA"};
        noServerDataField.mHeuristicType = "EMAIL_ADDRESS";
        noServerDataField.mAutocompleteAttr = "username email";

        FormFieldDataBuilder unknownServerPasswordField = new FormFieldDataBuilder();
        unknownServerPasswordField.mServerPredictions = new String[] {"UNKNOWN_TYPE", "EMPTY_TYPE"};
        unknownServerPasswordField.mHeuristicType = "UNKNOWN_TYPE";
        unknownServerPasswordField.mAutocompleteAttr = " current-password  CURRENT-PASSWORD ";
        unknownServerPasswordField.mType = "password";

        FormFieldDataBuilder serverOverrideField = new FormFieldDataBuilder();
        serverOverrideField.mServerPredictions = new String[] {"PASSWORD"};
        serverOverrideField.mHeuristicType = "USERNAME";
        serverOverrideField.mAutocompleteAttr = "email";

        FormData formData =
                new FormData(
                        /* sessionId= */ 123,
                        /* name= */ null,
                        /* host= */ null,
                        Arrays.asList(
                                noServerDataField.build(),
                                unknownServerPasswordField.build(),
                                serverOverrideField.build()));
        PrefillRequest prefillRequest = new PrefillRequest(formData);
        SparseArray<VirtualViewFillInfo> hintResults = prefillRequest.getPrefillHints();
        Assert.assertArrayEquals(
                new String[] {"email_address", "username", "email"},
                hintResults.valueAt(0).getAutofillHints());
        Assert.assertArrayEquals(
                new String[] {"current-password", "password"},
                hintResults.valueAt(1).getAutofillHints());
        Assert.assertArrayEquals(
                new String[] {"password"}, hintResults.valueAt(2).getAutofillHints());
    }
}
