// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.content.ContentResolver;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.provider.Settings;
import android.view.InputDevice;
import android.view.LayoutInflater;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewStub;
import android.view.accessibility.CaptioningManager.CaptionStyle;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.TextView;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;

/** Unit tests for {@link TtcCaptionsView}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(manifest = Config.NONE)
public class TtcCaptionsViewTest {
    private Activity mActivity;
    private FrameLayout mParent;
    // The page below the captions.
    private EditText mPage;
    private TtcCaptionsView mCaptions;
    private View mView;
    private TextView mUserText;
    private TextView mModelText;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mParent = new FrameLayout(mActivity);
        mPage = new EditText(mActivity);
        mParent.addView(mPage);
        mParent.addView(new ViewStub(mActivity));
        mParent.addView(new View(mActivity));
        mActivity.setContentView(mParent);
        mCaptions = TtcCaptionsView.create((ViewStub) mParent.getChildAt(1));
        mView = mCaptions.getViewForTesting();
        mUserText = mView.findViewById(R.id.ttc_captions_user);
        mModelText = mView.findViewById(R.id.ttc_captions_model);
    }

    @Test
    public void testCreatedHiddenInPlaceOfStub() {
        assertEquals(3, mParent.getChildCount());
        assertSame(mView, mParent.getChildAt(1));
        assertEquals(View.GONE, mView.getVisibility());

        mCaptions.destroy();
        assertNull(mView.getParent());
    }

    @Test
    public void testShowsTranscriptsWhileShown() {
        mCaptions.setTranscripts("Hello!", "");
        assertEquals(View.GONE, mView.getVisibility());

        mCaptions.setShown(true);
        assertEquals(View.VISIBLE, mView.getVisibility());
        assertEquals(
                mActivity.getString(R.string.ttc_captions_user, "Hello!"),
                mUserText.getText().toString());
        assertEquals(View.GONE, mModelText.getVisibility());

        mCaptions.setTranscripts("Hello!", "Hey there!");
        assertEquals(View.VISIBLE, mModelText.getVisibility());
        assertEquals(
                mActivity.getString(R.string.ttc_captions_model, "Hey there!"),
                mModelText.getText().toString());

        mCaptions.setShown(false);
        assertEquals(View.GONE, mView.getVisibility());

        // Nothing to show once the transcripts are cleared.
        mCaptions.setShown(true);
        mCaptions.setTranscripts("", "");
        assertEquals(View.GONE, mView.getVisibility());
    }

    @Test
    public void testKeepsNewestTextInView() {
        // Set before showing, as when captions are turned on during an exchange.
        mCaptions.setTranscripts("Hello!", "Hey there!\n".repeat(30));
        mCaptions.setShown(true);
        layOut();

        View content = ((FrameLayout) mView).getChildAt(0);
        assertTrue(content.getHeight() > mView.getHeight());
        assertEquals(
                content.getBottom() + mView.getPaddingBottom() - mView.getHeight(),
                mView.getScrollY());
    }

    @Test
    public void testDefaultCaptionStyleIsLightOnDark() {
        assertEquals(Color.WHITE, mUserText.getCurrentTextColor());
        // The default style has no typeface, so the captions keep theirs.
        TextView original =
                LayoutInflater.from(mActivity)
                        .inflate(R.layout.ttc_captions, mParent, false)
                        .findViewById(R.id.ttc_captions_user);
        assertEquals(original.getTypeface(), mUserText.getTypeface());
        assertEquals(Color.BLACK, getBackgroundColor());
        assertEquals(0f, mUserText.getShadowRadius(), 0f);
    }

    @Test
    public void testFollowsSystemCaptionStyle() {
        float defaultTextSize = mUserText.getTextSize();
        setCustomCaptionStyle(Color.YELLOW);

        assertEquals(Color.YELLOW, mUserText.getCurrentTextColor());
        assertEquals(Color.YELLOW, mModelText.getCurrentTextColor());
        assertEquals(2 * defaultTextSize, mUserText.getTextSize(), 0.01f);
        assertEquals(Color.BLUE, getBackgroundColor());
        // A drop shadow is offset.
        assertTrue(mUserText.getShadowRadius() > 0);
        assertTrue(mUserText.getShadowDx() > 0);
        // About three lines show at the larger size.
        mCaptions.setShown(true);
        mCaptions.setTranscripts("Hello!", "Hey there!\n".repeat(30));
        layOut();
        int padding =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.ttc_captions_padding_vertical);
        int spacing =
                mActivity.getResources().getDimensionPixelSize(R.dimen.ttc_captions_line_spacing);
        assertEquals(2 * padding + spacing + 3 * mUserText.getLineHeight(), mView.getHeight());

        // Not once destroyed.
        mCaptions.destroy();
        setCustomCaptionStyle(Color.GREEN);
        assertEquals(Color.YELLOW, mUserText.getCurrentTextColor());
    }

    @Test
    public void testTransparentBackgroundFallsBack() {
        ContentResolver resolver = mActivity.getContentResolver();
        // A custom style with the background "None".
        Settings.Secure.putInt(resolver, "accessibility_captioning_preset", -1);
        Settings.Secure.putInt(resolver, "accessibility_captioning_background_color", 0);
        Settings.Secure.putInt(resolver, "accessibility_captioning_window_color", Color.DKGRAY);
        ShadowLooper.idleMainLooper();
        assertEquals(Color.DKGRAY, getBackgroundColor());

        // Nor a window color.
        Settings.Secure.putInt(resolver, "accessibility_captioning_window_color", 0);
        ShadowLooper.idleMainLooper();
        assertEquals(Color.BLACK, getBackgroundColor());
    }

    @Test
    public void testSetByAppLooksLikeLiveCaption() {
        // "Set by app", which leaves every color to the app.
        Settings.Secure.putInt(
                mActivity.getContentResolver(), "accessibility_captioning_preset", 4);
        ShadowLooper.idleMainLooper();

        assertEquals(
                SemanticColorUtils.getColorOnSurface(mActivity), mUserText.getCurrentTextColor());
        assertEquals(
                SemanticColorUtils.getColorSurfaceContainerHighest(mActivity),
                getBackgroundColor());
        assertEquals(0f, mUserText.getShadowRadius(), 0f);
    }

    @Test
    public void testNeverTakesFocus() {
        assertTrue(mPage.requestFocus());
        mCaptions.setShown(true);
        mCaptions.setTranscripts("Hello!", "Hey there! ".repeat(100));
        ShadowLooper.idleMainLooper();

        assertFalse(mView.isFocusable());
        assertTrue(mPage.hasFocus());
    }

    @Test
    public void testLetsInputThroughToThePage() {
        mCaptions.setShown(true);
        // Long enough to scroll.
        mCaptions.setTranscripts("Hello!", "Hey there!\n".repeat(30));
        layOut();
        int scrollY = mView.getScrollY();
        int[] pageEvents = new int[2];
        mPage.setOnTouchListener((v, event) -> ++pageEvents[0] > 0);
        mPage.setOnGenericMotionListener((v, event) -> ++pageEvents[1] > 0);
        float x = mView.getLeft() + mView.getWidth() / 2f;
        float y = mView.getTop() + mView.getHeight() / 2f;

        MotionEvent touch = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, x, y, 0);
        mParent.dispatchTouchEvent(touch);
        touch.recycle();
        // A mouse wheel scroll up, which the captions would otherwise take.
        MotionEvent.PointerProperties pointer = new MotionEvent.PointerProperties();
        pointer.toolType = MotionEvent.TOOL_TYPE_MOUSE;
        MotionEvent.PointerCoords coords = new MotionEvent.PointerCoords();
        coords.x = x;
        coords.y = y;
        coords.setAxisValue(MotionEvent.AXIS_VSCROLL, 1f);
        MotionEvent scroll =
                MotionEvent.obtain(
                        0,
                        0,
                        MotionEvent.ACTION_SCROLL,
                        1,
                        new MotionEvent.PointerProperties[] {pointer},
                        new MotionEvent.PointerCoords[] {coords},
                        0,
                        0,
                        1f,
                        1f,
                        0,
                        0,
                        InputDevice.SOURCE_MOUSE,
                        0);
        mParent.dispatchGenericMotionEvent(scroll);
        scroll.recycle();

        assertEquals(1, pageEvents[0]);
        assertEquals(1, pageEvents[1]);
        assertEquals(scrollY, mView.getScrollY());
    }

    @Test
    public void testHoverReachesTheLines() {
        mCaptions.setShown(true);
        mCaptions.setTranscripts("Hello!", "Hey there!");
        layOut();
        int[] hoverEvents = new int[1];
        mUserText.setOnHoverListener((v, event) -> ++hoverEvents[0] > 0);
        // E.g. explore-by-touch finding the line under the finger.
        float x = mView.getLeft() + mUserText.getLeft() + mUserText.getWidth() / 2f;
        float y = mView.getTop() + mUserText.getTop() + mUserText.getHeight() / 2f;

        MotionEvent hover = MotionEvent.obtain(0, 0, MotionEvent.ACTION_HOVER_ENTER, x, y, 0);
        hover.setSource(InputDevice.SOURCE_TOUCHSCREEN);
        mParent.dispatchGenericMotionEvent(hover);
        hover.recycle();

        assertTrue(hoverEvents[0] > 0);
    }

    private void layOut() {
        mParent.measure(
                View.MeasureSpec.makeMeasureSpec(1000, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(800, View.MeasureSpec.EXACTLY));
        mParent.layout(0, 0, 1000, 800);
    }

    /** Sets a custom system caption style, on blue with a drop shadow, at twice the size. */
    private void setCustomCaptionStyle(int textColor) {
        ContentResolver resolver = mActivity.getContentResolver();
        Settings.Secure.putFloat(resolver, "accessibility_captioning_font_scale", 2f);
        Settings.Secure.putInt(resolver, "accessibility_captioning_preset", -1);
        Settings.Secure.putInt(resolver, "accessibility_captioning_foreground_color", textColor);
        Settings.Secure.putInt(resolver, "accessibility_captioning_background_color", Color.BLUE);
        Settings.Secure.putInt(
                resolver, "accessibility_captioning_edge_type", CaptionStyle.EDGE_TYPE_DROP_SHADOW);
        ShadowLooper.idleMainLooper();
    }

    private int getBackgroundColor() {
        return ((GradientDrawable) mView.getBackground()).getColor().getDefaultColor();
    }
}
