// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.reader_mode;

import static androidx.test.espresso.matcher.ViewMatchers.withId;

import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;

import androidx.test.espresso.action.Press;
import androidx.test.espresso.action.Tap;

import com.google.android.material.slider.Slider;

import org.chromium.base.test.transit.TripBuilder;
import org.chromium.base.test.transit.ViewElement;
import org.chromium.base.test.util.ForgivingClickAction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.R;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.ui.BottomSheetFacility;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;

/** Facility representing the expanded Reader Mode bottom sheet. */
@NullMarked
public class ReaderModeBottomSheetExpandedFacility extends BottomSheetFacility<CtaPageStation> {
    public final ViewElement<View> titleElement;
    public final ViewElement<View> lightModeButton;
    public final ViewElement<View> sepiaModeButton;
    public final ViewElement<View> darkModeButton;
    public final ViewElement<Slider> fontSizeSlider;
    public final ViewElement<View> fontSansSerifButton;
    public final ViewElement<View> fontSerifButton;
    public final ViewElement<View> fontMonospaceButton;

    public ReaderModeBottomSheetExpandedFacility() {
        super(SheetState.FULL);
        titleElement = declareDescendantView(withId(R.id.title));
        lightModeButton = declareDescendantView(withId(R.id.light_mode));
        sepiaModeButton = declareDescendantView(withId(R.id.sepia_mode));
        darkModeButton = declareDescendantView(withId(R.id.dark_mode));
        fontSizeSlider = declareDescendantView(Slider.class, withId(R.id.font_size_slider));
        fontSansSerifButton = declareDescendantView(withId(R.id.font_sans_serif));
        fontSerifButton = declareDescendantView(withId(R.id.font_serif));
        fontMonospaceButton = declareDescendantView(withId(R.id.font_monospace));
    }

    /** Start a Transition by clicking the font size slider at its maximum value. */
    public TripBuilder setMaxFontSizeTo() {
        return clickFontSizeSliderEndTo(/* toMax= */ true);
    }

    /** Start a Transition by clicking the font size slider at its minimum value. */
    public TripBuilder setMinFontSizeTo() {
        return clickFontSizeSliderEndTo(/* toMax= */ false);
    }

    /** Collapse the bottom sheet back to peek state. */
    public ReaderModeBottomSheetPeekFacility collapse() {
        return pressBackTo().replaceFacility(new ReaderModeBottomSheetPeekFacility());
    }

    private TripBuilder clickFontSizeSliderEndTo(boolean toMax) {
        return fontSizeSlider.performViewActionTo(
                new ForgivingClickAction(
                        Tap.SINGLE,
                        view -> {
                            Slider slider = (Slider) view;
                            int[] location = new int[2];
                            slider.getLocationOnScreen(location);
                            boolean isRtl =
                                    slider.getLayoutDirection() == View.LAYOUT_DIRECTION_RTL;
                            boolean atRight = toMax ^ isRtl;
                            float trackStart = slider.getTrackSidePadding();
                            float trackEnd = trackStart + slider.getTrackWidth();
                            float localX = atRight ? trackEnd : trackStart;
                            localX = Math.max(0f, Math.min(slider.getWidth() - 1f, localX));
                            float y = location[1] + slider.getHeight() / 2f;
                            return new float[] {location[0] + localX, y};
                        },
                        Press.FINGER,
                        InputDevice.SOURCE_UNKNOWN,
                        MotionEvent.BUTTON_PRIMARY));
    }
}
