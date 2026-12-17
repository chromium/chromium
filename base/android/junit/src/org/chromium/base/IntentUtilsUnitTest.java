// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;

import android.app.PendingIntent;
import android.app.assist.AssistContent;
import android.content.ClipData;
import android.content.Intent;
import android.net.Uri;
import android.os.BadParcelableException;
import android.os.Build;
import android.os.Bundle;
import android.os.Parcel;
import android.os.Parcelable;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.util.ReflectionHelpers;

import org.chromium.base.test.BaseRobolectricTestRunner;

/** Robolectric unit tests for {@link IntentUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class IntentUtilsUnitTest {
    @Test
    public void testSanitizeAssistContentIntent_clearsExtrasAndPreservesActionData() {
        AssistContent emptyContent = new AssistContent();
        IntentUtils.sanitizeAssistContentIntent(emptyContent);
        assertNull(emptyContent.getIntent());

        Bundle nestedBundle = new Bundle();
        nestedBundle.putString("nested_key", "nested_value");
        PendingIntent pendingIntent =
                PendingIntent.getActivity(
                        ContextUtils.getApplicationContext(),
                        /* requestCode= */ 0,
                        new Intent(Intent.ACTION_MAIN),
                        PendingIntent.FLAG_IMMUTABLE);

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra("string_extra", "value");
        intent.putExtra("bundle_extra", nestedBundle);
        intent.putExtra("pending_intent_extra", pendingIntent);
        intent.setClipData(ClipData.newPlainText("label", "text"));
        intent.setSelector(new Intent(Intent.ACTION_MAIN).putExtra("selector_extra", "value"));
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            intent.setIdentifier("test_identifier");
        }

        AssistContent content = new AssistContent();
        ReflectionHelpers.callInstanceMethod(
                content,
                "setDefaultIntent",
                ReflectionHelpers.ClassParameter.from(Intent.class, intent));

        IntentUtils.sanitizeAssistContentIntent(content);

        assertFalse(content.isAppProvidedIntent());
        assertNotNull(content.getIntent());
        assertEquals(Intent.ACTION_VIEW, content.getIntent().getAction());
        assertEquals(Uri.parse("https://example.com"), content.getIntent().getData());
        assertNull(content.getIntent().getExtras());
        assertNull(content.getIntent().getClipData());
        assertNull(content.getIntent().getSelector());
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            assertNull(content.getIntent().getIdentifier());
        }
        assertEquals("nested_value", nestedBundle.getString("nested_key"));
    }

    @Test
    public void testSanitizeAssistContentIntent_avoidsUnparcelAndDoesNotMutateSharedBundle() {
        Intent raw = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        raw.putExtra("malformed", new ThrowingParcelable());
        raw.setClipData(ClipData.newPlainText("label", "text"));
        raw.setSelector(new Intent(Intent.ACTION_MAIN).putExtra("selector_extra", "value"));
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            raw.setIdentifier("test_identifier");
        }

        Parcel parcel = Parcel.obtain();
        Intent parceled;
        try {
            raw.writeToParcel(parcel, 0);
            parcel.setDataPosition(0);
            parceled = Intent.CREATOR.createFromParcel(parcel);
            parceled.setExtrasClassLoader(IntentUtilsUnitTest.class.getClassLoader());
        } finally {
            parcel.recycle();
        }

        AssistContent parceledContent = new AssistContent();
        ReflectionHelpers.callInstanceMethod(
                parceledContent,
                "setDefaultIntent",
                ReflectionHelpers.ClassParameter.from(Intent.class, parceled));

        IntentUtils.sanitizeAssistContentIntent(parceledContent);

        assertFalse(parceledContent.isAppProvidedIntent());
        assertNotNull(parceledContent.getIntent());
        assertEquals(Intent.ACTION_VIEW, parceledContent.getIntent().getAction());
        assertEquals(Uri.parse("https://example.com"), parceledContent.getIntent().getData());
        assertNull(parceledContent.getIntent().getExtras());
        assertNull(parceledContent.getIntent().getClipData());
        assertNull(parceledContent.getIntent().getSelector());
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            assertNull(parceledContent.getIntent().getIdentifier());
        }

        Bundle sharedBundle = new Bundle();
        sharedBundle.putString("shared_key", "shared_value");
        Intent original = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        original.putExtras(sharedBundle);
        Intent copy = new Intent(original);

        AssistContent sharedContent = new AssistContent();
        ReflectionHelpers.callInstanceMethod(
                sharedContent,
                "setDefaultIntent",
                ReflectionHelpers.ClassParameter.from(Intent.class, copy));

        IntentUtils.sanitizeAssistContentIntent(sharedContent);

        assertFalse(sharedContent.isAppProvidedIntent());
        assertNull(copy.getExtras());
        assertEquals("shared_value", sharedBundle.getString("shared_key"));
        assertEquals("shared_value", original.getStringExtra("shared_key"));
    }

    private static class ThrowingParcelable implements Parcelable {
        public static final Creator<ThrowingParcelable> CREATOR =
                new Creator<>() {
                    @Override
                    public ThrowingParcelable createFromParcel(Parcel in) {
                        throw new BadParcelableException("Simulated unparcel failure");
                    }

                    @Override
                    public ThrowingParcelable[] newArray(int size) {
                        return new ThrowingParcelable[size];
                    }
                };

        @Override
        public int describeContents() {
            return 0;
        }

        @Override
        public void writeToParcel(Parcel dest, int flags) {}
    }
}
