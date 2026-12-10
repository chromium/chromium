// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions.basic;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.content.Context;
import android.content.pm.ApplicationInfo;
import android.graphics.Color;
import android.graphics.Typeface;
import android.text.Layout;
import android.text.Spanned;
import android.text.TextUtils;
import android.text.style.ForegroundColorSpan;
import android.text.style.StyleSpan;
import android.view.ContextThemeWrapper;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.TextView;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.annotation.GraphicsMode;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.omnibox.styles.SuggestionSpannable;
import org.chromium.chrome.browser.omnibox.suggestions.SuggestionCommonProperties;
import org.chromium.chrome.browser.omnibox.suggestions.base.BaseSuggestionView;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.components.omnibox.OmniboxFeatureList;
import org.chromium.ui.accessibility.AccessibilityStateTestHelper;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;

import java.util.function.Supplier;

/**
 * Tests for {@link SuggestionViewViewBinder}.
 *
 * <p>TextView.setText always stores a fresh copy of the supplied CharSequence, so the identity of
 * getText() tells whether the last bind reached the TextView.
 */
@RunWith(BaseRobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
public class SuggestionViewViewBinderUnitTest {
    private static final String ANNOUNCEMENT = "Google. Search. 1 of 3 in the group Trending.";

    /** Fake supplier that records how many times the binder resolved it. */
    private static class CountingSupplier implements Supplier<String> {
        int mCallCount;

        @Override
        public String get() {
            mCallCount++;
            return ANNOUNCEMENT;
        }
    }

    private final CountingSupplier mContentDescriptionSupplier = new CountingSupplier();
    private PropertyModel mModel;
    private TwoLineSuggestionView mView;

    @Before
    public void setUp() {
        Context context =
                new ContextThemeWrapper(
                        ContextUtils.getApplicationContext(), R.style.Theme_BrowserUI_DayNight);
        var resourceProvider = new OmniboxResourceProvider(context, BrandedColorScheme.APP_DEFAULT);
        mView =
                (TwoLineSuggestionView)
                        LayoutInflater.from(context)
                                .inflate(R.layout.omnibox_basic_suggestion, null);
        mModel =
                new PropertyModel.Builder(SuggestionViewProperties.ALL_KEYS)
                        .with(SuggestionCommonProperties.RESOURCE_PROVIDER, resourceProvider)
                        .build();
        BaseSuggestionView<TwoLineSuggestionView> baseView = new BaseSuggestionView<>(mView);
        context.getApplicationInfo().flags |= ApplicationInfo.FLAG_SUPPORTS_RTL;
        Robolectric.buildActivity(Activity.class).setup().get().setContentView(baseView);
        ShadowLooper.idleMainLooper();
        PropertyModelChangeProcessor.create(mModel, baseView, new SuggestionViewViewBinder());
    }

    private static SuggestionSpannable colored(String text, int color) {
        var span = new SuggestionSpannable(text);
        span.setSpan(
                new ForegroundColorSpan(color), 0, text.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        return span;
    }

    @Test
    public void line1_skipsSetText_whenReboundWithEqualSpannable() {
        mModel.set(SuggestionViewProperties.TEXT_LINE_1_TEXT, colored("query", Color.RED));
        CharSequence applied = mView.getLine1().getText();
        assertEquals("query", applied.toString());

        // A fresh-but-equal instance (what a rebuilt model list produces) is a no-op.
        mModel.set(SuggestionViewProperties.TEXT_LINE_1_TEXT, colored("query", Color.RED));
        assertSame(applied, mView.getLine1().getText());
    }

    @Test
    public void line1_setsText_whenTextOrSpansDiffer() {
        mModel.set(SuggestionViewProperties.TEXT_LINE_1_TEXT, colored("query", Color.RED));
        CharSequence first = mView.getLine1().getText();

        mModel.set(SuggestionViewProperties.TEXT_LINE_1_TEXT, colored("query2", Color.RED));
        CharSequence second = mView.getLine1().getText();
        assertNotSame(first, second);
        assertEquals("query2", second.toString());

        // Same text, different color span (e.g. theme change) must be re-applied.
        mModel.set(SuggestionViewProperties.TEXT_LINE_1_TEXT, colored("query2", Color.BLUE));
        assertNotSame(second, mView.getLine1().getText());
    }

    @Test
    public void line2_skipsSetText_whenReboundWithEqualSpannable() {
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_TEXT, colored("example.com", Color.RED));
        CharSequence applied = mView.getLine2().getText();
        assertEquals("example.com", applied.toString());
        assertEquals(View.VISIBLE, mView.getLine2().getVisibility());

        mModel.set(SuggestionViewProperties.TEXT_LINE_2_TEXT, colored("example.com", Color.RED));
        assertSame(applied, mView.getLine2().getText());
        assertEquals(View.VISIBLE, mView.getLine2().getVisibility());
    }

    @Test
    public void line2_hiddenAndShownAgain_doesNotResetUnchangedText() {
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_TEXT, colored("example.com", Color.RED));
        CharSequence applied = mView.getLine2().getText();

        mModel.set(SuggestionViewProperties.TEXT_LINE_2_TEXT, null);
        assertEquals(View.GONE, mView.getLine2().getVisibility());
        assertSame(applied, mView.getLine2().getText());

        // The view still holds the same text, so showing it again is free.
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_TEXT, colored("example.com", Color.RED));
        assertEquals(View.VISIBLE, mView.getLine2().getVisibility());
        assertSame(applied, mView.getLine2().getText());
    }

    @Test
    public void line2_setsText_whenTextOrSpansDiffer() {
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_TEXT, colored("example.com", Color.RED));
        CharSequence first = mView.getLine2().getText();

        mModel.set(SuggestionViewProperties.TEXT_LINE_2_TEXT, colored("example.org", Color.RED));
        CharSequence second = mView.getLine2().getText();
        assertNotSame(first, second);
        assertEquals("example.org", second.toString());
        assertEquals(View.VISIBLE, mView.getLine2().getVisibility());

        // Same text, different color span must be re-applied.
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_TEXT, colored("example.org", Color.BLUE));
        assertNotSame(second, mView.getLine2().getText());
        assertEquals(View.VISIBLE, mView.getLine2().getVisibility());
    }

    @Test
    public void setTextIfChanged_comparesAgainstWhatTheViewActuallyShows() {
        // There is no cached copy of the bound text: if something else writes to the TextView,
        // the next equal bind is applied again rather than being skipped against stale state.
        TextView tv = mView.getLine1();
        SuggestionViewViewBinder.setTextIfChanged(tv, colored("query", Color.RED));
        tv.setText("something else");

        SuggestionViewViewBinder.setTextIfChanged(tv, colored("query", Color.RED));
        assertEquals("query", tv.getText().toString());
    }

    @Test
    public void setTextIfChanged_nullClearsText() {
        TextView tv = mView.getLine1();
        SuggestionViewViewBinder.setTextIfChanged(tv, colored("query", Color.RED));
        assertEquals("query", tv.getText().toString());

        SuggestionViewViewBinder.setTextIfChanged(tv, null);
        assertEquals("", tv.getText().toString());
    }

    @Test
    public void setTextIfChanged_mutatedSpannableIsNotMistakenForCurrentText() {
        // Mutating a spannable after binding cannot cause a skipped update, because the comparison
        // is against the TextView's own copy rather than the caller's instance.
        TextView tv = mView.getLine1();
        SuggestionSpannable bound = colored("query", Color.RED);
        SuggestionViewViewBinder.setTextIfChanged(tv, bound);
        CharSequence shown = tv.getText();
        bound.setSpan(new StyleSpan(Typeface.BOLD), 0, 2, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);

        SuggestionViewViewBinder.setTextIfChanged(tv, bound);
        assertNotSame(shown, tv.getText());
        assertEquals(1, ((Spanned) tv.getText()).getSpans(0, 5, StyleSpan.class).length);
    }

    /** The binder checks AccessibilityManager state, which the fake delegate derives from this. */
    private static void setAccessibilityServiceEnabled(boolean enabled) {
        AccessibilityStateTestHelper.setIsAnyAccessibilityServiceEnabledForTesting(enabled);
    }

    @Test
    public void contentDescription_notResolvedWhenAccessibilityDisabled() {
        setAccessibilityServiceEnabled(false);

        mModel.set(
                SuggestionViewProperties.CONTENT_DESCRIPTION_SUPPLIER, mContentDescriptionSupplier);

        assertEquals(0, mContentDescriptionSupplier.mCallCount);
        assertNull(mView.getContentDescription());
    }

    @Test
    public void contentDescription_resolvedWhenAccessibilityEnabled() {
        setAccessibilityServiceEnabled(true);

        mModel.set(
                SuggestionViewProperties.CONTENT_DESCRIPTION_SUPPLIER, mContentDescriptionSupplier);

        assertEquals(1, mContentDescriptionSupplier.mCallCount);
        assertEquals(ANNOUNCEMENT, mView.getContentDescription());
    }

    @Test
    public void contentDescription_clearedWhenSupplierRemoved() {
        setAccessibilityServiceEnabled(true);
        mModel.set(
                SuggestionViewProperties.CONTENT_DESCRIPTION_SUPPLIER, mContentDescriptionSupplier);
        assertEquals(ANNOUNCEMENT, mView.getContentDescription());

        mModel.set(SuggestionViewProperties.CONTENT_DESCRIPTION_SUPPLIER, null);

        assertNull(mView.getContentDescription());
    }

    @Test
    public void contentDescription_staleValueClearedWhenAccessibilityDisabled() {
        // Simulates a recycled row that was last bound while an accessibility service was running.
        setAccessibilityServiceEnabled(true);
        mModel.set(
                SuggestionViewProperties.CONTENT_DESCRIPTION_SUPPLIER, mContentDescriptionSupplier);
        assertEquals(ANNOUNCEMENT, mView.getContentDescription());

        setAccessibilityServiceEnabled(false);
        mModel.set(SuggestionViewProperties.CONTENT_DESCRIPTION_SUPPLIER, () -> "unused");

        assertNull(mView.getContentDescription());
    }

    @Test
    public void line1_wrapAndUnwrapTogglesFadingEdgeAndEllipsis() {
        TextView line1 = mView.getLine1();
        assertTrue(line1.isHorizontalFadingEdgeEnabled());
        assertNull(line1.getEllipsize());

        mModel.set(SuggestionViewProperties.TEXT_LINE_1_WRAP, true);
        assertEquals(2, line1.getMaxLines());
        assertEquals(TextUtils.TruncateAt.END, line1.getEllipsize());
        assertFalse(line1.isHorizontalFadingEdgeEnabled());

        mModel.set(SuggestionViewProperties.TEXT_LINE_1_WRAP, false);
        assertEquals(1, line1.getMaxLines());
        assertNull(line1.getEllipsize());
        assertTrue(line1.isHorizontalFadingEdgeEnabled());
    }

    @Test
    public void line2_urlNeverWrapsRegardlessOfPropertyOrder() {
        TextView line2 = mView.getLine2();
        mModel.set(
                SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE,
                SuggestionViewProperties.TextLine2ContentDisplayType.URL);
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_WRAP, true);
        assertEquals(1, line2.getMaxLines());
        assertNull(line2.getEllipsize());
        assertTrue(line2.isHorizontalFadingEdgeEnabled());

        // Switching to DESCRIPTION while WRAP is already true enables wrapping.
        mModel.set(
                SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE,
                SuggestionViewProperties.TextLine2ContentDisplayType.DESCRIPTION);
        assertEquals(2, line2.getMaxLines());
        assertEquals(TextUtils.TruncateAt.END, line2.getEllipsize());
        assertFalse(line2.isHorizontalFadingEdgeEnabled());

        // Switching back to URL while WRAP remains true restores single-line fading edge.
        mModel.set(
                SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE,
                SuggestionViewProperties.TextLine2ContentDisplayType.URL);
        assertEquals(1, line2.getMaxLines());
        assertNull(line2.getEllipsize());
        assertTrue(line2.isHorizontalFadingEdgeEnabled());
    }

    @Test
    public void line2_descriptionWrapAndUnwrapTogglesFadingEdgeAndEllipsis() {
        TextView line2 = mView.getLine2();
        mModel.set(
                SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE,
                SuggestionViewProperties.TextLine2ContentDisplayType.DESCRIPTION);

        mModel.set(SuggestionViewProperties.TEXT_LINE_2_WRAP, true);
        assertEquals(2, line2.getMaxLines());
        assertEquals(TextUtils.TruncateAt.END, line2.getEllipsize());
        assertFalse(line2.isHorizontalFadingEdgeEnabled());

        mModel.set(SuggestionViewProperties.TEXT_LINE_2_WRAP, false);
        assertEquals(1, line2.getMaxLines());
        assertNull(line2.getEllipsize());
        assertTrue(line2.isHorizontalFadingEdgeEnabled());
    }

    private static void measureAndLayout(View view) {
        view.measure(
                View.MeasureSpec.makeMeasureSpec(400, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
        view.layout(0, 0, view.getMeasuredWidth(), view.getMeasuredHeight());
        view.getViewTreeObserver().dispatchOnPreDraw();
    }

    @Test
    public void line2_layoutDirectionChangeTriggersRelayoutForLtrUrl() {
        mView.getContext().getApplicationInfo().flags |= ApplicationInfo.FLAG_SUPPORTS_RTL;
        View suggestionView = (View) mView.getParent();
        mModel.set(
                SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE,
                SuggestionViewProperties.TextLine2ContentDisplayType.URL);
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_TEXT, colored("google.com", Color.RED));
        TextView line2 = mView.getLine2();
        measureAndLayout(suggestionView);
        assertEquals(Layout.Alignment.ALIGN_LEFT, line2.getLayout().getAlignment());

        // LTR -> RTL should rebuild the text layout with right alignment for LTR URL text.
        suggestionView.setLayoutDirection(View.LAYOUT_DIRECTION_RTL);
        assertTrue(line2.isLayoutRequested());
        ShadowLooper.idleMainLooper();
        measureAndLayout(suggestionView);
        assertEquals(View.TEXT_DIRECTION_LTR, line2.getTextDirection());
        assertEquals(Layout.Alignment.ALIGN_RIGHT, line2.getLayout().getAlignment());

        // Re-applying or reattaching with the same RTL layout direction must be a no-op.
        suggestionView.setLayoutDirection(View.LAYOUT_DIRECTION_RTL);
        mView.onRtlPropertiesChanged(View.LAYOUT_DIRECTION_RTL);
        assertFalse(line2.isLayoutRequested());

        // RTL -> LTR should rebuild the text layout back to left alignment.
        suggestionView.setLayoutDirection(View.LAYOUT_DIRECTION_LTR);
        assertTrue(line2.isLayoutRequested());
        ShadowLooper.idleMainLooper();
        measureAndLayout(suggestionView);
        assertEquals(View.TEXT_DIRECTION_LTR, line2.getTextDirection());
        assertEquals(Layout.Alignment.ALIGN_LEFT, line2.getLayout().getAlignment());
    }

    @Test
    public void line2_overflowingUrlScrollsDomainEndIntoView() {
        View suggestionView = (View) mView.getParent();
        String domain = "sub.".repeat(100) + "attacker.example.com";
        String url = domain + "/some/long/path";
        int domainEndIndex = domain.length();
        mModel.set(
                SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE,
                SuggestionViewProperties.TextLine2ContentDisplayType.URL);
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_TEXT, colored(url, Color.RED));
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX, domainEndIndex);
        TextView line2 = mView.getLine2();
        measureAndLayout(suggestionView);

        assertTrue(line2.getScrollX() > 0);
    }

    @Test
    public void line2_shortDomainWithOverflowingPathStaysAtStart() {
        View suggestionView = (View) mView.getParent();
        String url = "a.com" + "/long".repeat(85);
        int domainEndIndex = "a.com".length();
        mModel.set(
                SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE,
                SuggestionViewProperties.TextLine2ContentDisplayType.URL);
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_TEXT, colored(url, Color.RED));
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX, domainEndIndex);
        TextView line2 = mView.getLine2();
        measureAndLayout(suggestionView);

        int availableWidth =
                line2.getWidth() - line2.getTotalPaddingLeft() - line2.getTotalPaddingRight();
        assertTrue(
                line2.getLayout().getLineRight(0) - line2.getLayout().getLineLeft(0)
                        > availableWidth);
        assertEquals(0, line2.getScrollX());
    }

    @Test
    public void line2_zeroDomainEndIndexDoesNotScroll() {
        View suggestionView = (View) mView.getParent();
        String domain = "sub.".repeat(100) + "attacker.example.com";
        mModel.set(
                SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE,
                SuggestionViewProperties.TextLine2ContentDisplayType.URL);
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_TEXT, colored(domain, Color.RED));
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX, 0);
        TextView line2 = mView.getLine2();
        measureAndLayout(suggestionView);

        int availableWidth =
                line2.getWidth() - line2.getTotalPaddingLeft() - line2.getTotalPaddingRight();
        assertTrue(
                line2.getLayout().getLineRight(0) - line2.getLayout().getLineLeft(0)
                        > availableWidth);
        assertEquals(0, line2.getScrollX());
    }

    @Test
    public void line2_rebindingRecycledViewResetsScrollPosition() {
        View suggestionView = (View) mView.getParent();
        String domain = "sub.".repeat(100) + "attacker.example.com";
        mModel.set(
                SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE,
                SuggestionViewProperties.TextLine2ContentDisplayType.URL);
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_TEXT, colored(domain + "/path", Color.RED));
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX, domain.length());
        TextView line2 = mView.getLine2();
        measureAndLayout(suggestionView);
        assertTrue(line2.getScrollX() > 0);

        // Rebinding to a shorter domain with an overflowing path must reset scrollX to 0.
        mModel.set(
                SuggestionViewProperties.TEXT_LINE_2_TEXT,
                colored("a.com" + "/long".repeat(85), Color.RED));
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX, "a.com".length());
        measureAndLayout(suggestionView);
        int availableWidth =
                line2.getWidth() - line2.getTotalPaddingLeft() - line2.getTotalPaddingRight();
        assertTrue(
                line2.getLayout().getLineRight(0) - line2.getLayout().getLineLeft(0)
                        > availableWidth);
        assertEquals(0, line2.getScrollX());

        // Scroll again, then reset only the offset to 0 without changing the text.
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_TEXT, colored(domain + "/path", Color.RED));
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX, domain.length());
        measureAndLayout(suggestionView);
        assertTrue(line2.getScrollX() > 0);

        mModel.set(SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX, 0);
        assertTrue(mView.isLayoutRequested());
        measureAndLayout(suggestionView);
        assertEquals(0, line2.getScrollX());
    }

    @Test
    public void line2_sameDomainEndIndexRebindRequestsLayout() {
        View suggestionView = (View) mView.getParent();
        String domain1 = "a.".repeat(250) + "example.com";
        String domain2 = "b.".repeat(250) + "example.org";
        assertEquals(domain1.length(), domain2.length());

        mModel.set(
                SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE,
                SuggestionViewProperties.TextLine2ContentDisplayType.URL);
        mModel.set(
                SuggestionViewProperties.TEXT_LINE_2_TEXT, colored(domain1 + "/path1", Color.RED));
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX, domain1.length());
        measureAndLayout(suggestionView);
        assertFalse(mView.isLayoutRequested());
        assertTrue(mView.getLine2().getScrollX() > 0);

        // Rebind to a different URL with the exact same domainEndIndex; onLine2TextChanged() must
        // request layout so onLayout() recomputes scrollX for the new Layout.
        mModel.set(
                SuggestionViewProperties.TEXT_LINE_2_TEXT, colored(domain2 + "/path2", Color.RED));
        assertTrue(mView.isLayoutRequested());
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_SUGGEST_SECURE_URLS)
    public void line2_overflowingUrlDoesNotScrollWhenFeatureDisabled() {
        View suggestionView = (View) mView.getParent();
        String domain = "sub.".repeat(100) + "attacker.example.com";
        mModel.set(
                SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE,
                SuggestionViewProperties.TextLine2ContentDisplayType.URL);
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_TEXT, colored(domain + "/path", Color.RED));
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX, domain.length());
        TextView line2 = mView.getLine2();
        measureAndLayout(suggestionView);

        assertEquals(0, line2.getScrollX());
    }

    @Test
    public void line2_rtlPreservesNaturalAlignmentAndScrollsOverflowingDomain() {
        mView.getContext().getApplicationInfo().flags |= ApplicationInfo.FLAG_SUPPORTS_RTL;
        View suggestionView = (View) mView.getParent();
        suggestionView.setLayoutDirection(View.LAYOUT_DIRECTION_RTL);

        TextView line2 = mView.getLine2();
        mModel.set(
                SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE,
                SuggestionViewProperties.TextLine2ContentDisplayType.URL);

        // Fitting URL with offset == 0 keeps TextView's natural RTL scroll position.
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_TEXT, colored("google.com", Color.RED));
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX, 0);
        ShadowLooper.idleMainLooper();
        measureAndLayout(suggestionView);
        int availableWidth =
                line2.getWidth() - line2.getTotalPaddingLeft() - line2.getTotalPaddingRight();
        int naturalRtlScrollX = line2.getScrollX();
        assertTrue(naturalRtlScrollX > 0);
        assertEquals(
                Math.round(line2.getLayout().getLineRight(0)) - availableWidth, naturalRtlScrollX);

        // Fitting URL with domainEndIndex > 0 preserves the same natural RTL scroll position.
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_TEXT, colored("a.com/foo", Color.RED));
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX, "a.com".length());
        measureAndLayout(suggestionView);
        assertEquals(naturalRtlScrollX, line2.getScrollX());

        // Overflowing domain scrolls so the domain end is visible at the right edge of the
        // viewport.
        String domain = "sub.".repeat(100) + "attacker.example.com";
        mModel.set(
                SuggestionViewProperties.TEXT_LINE_2_TEXT,
                colored(domain + "/some/long/path", Color.RED));
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX, domain.length());
        measureAndLayout(suggestionView);
        int expectedDomainEndScrollX =
                Math.round(line2.getLayout().getPrimaryHorizontal(domain.length()))
                        - availableWidth;
        assertEquals(expectedDomainEndScrollX, line2.getScrollX());
    }

    @Test
    public void line2_rtlIdnDomainWithOverflowingRtlPathKeepsDomainVisible() {
        View suggestionView = (View) mView.getParent();
        String domain = "مثال.إختبار";
        String path = "/" + "مسار_".repeat(100);
        mModel.set(
                SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE,
                SuggestionViewProperties.TextLine2ContentDisplayType.URL);
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_TEXT, colored(domain + path, Color.RED));
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX, domain.length());
        TextView line2 = mView.getLine2();
        measureAndLayout(suggestionView);

        // RTL domain sits on the right side of the RTL run (above domainEndX), so the viewport
        // must include the domain on the right rather than scrolling left into the path.
        float domainEndX = line2.getLayout().getPrimaryHorizontal(domain.length());
        int availableWidth =
                line2.getWidth() - line2.getTotalPaddingLeft() - line2.getTotalPaddingRight();
        assertTrue(line2.getScrollX() <= domainEndX);
        assertTrue(
                line2.getScrollX() + availableWidth
                        >= Math.floor(
                                domainEndX + Layout.getDesiredWidth(domain, line2.getPaint())));
    }

    @Test
    public void line2_rtlIdnDomainWithDigitsKeepsDomainVisible() {
        View suggestionView = (View) mView.getParent();
        String domain = "موقع24.مصر";
        String path = "/" + "مسار_".repeat(100);
        mModel.set(
                SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE,
                SuggestionViewProperties.TextLine2ContentDisplayType.URL);
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_TEXT, colored(domain + path, Color.RED));
        mModel.set(SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX, domain.length());
        TextView line2 = mView.getLine2();
        measureAndLayout(suggestionView);

        float domainEndX = line2.getLayout().getPrimaryHorizontal(domain.length());
        int availableWidth =
                line2.getWidth() - line2.getTotalPaddingLeft() - line2.getTotalPaddingRight();
        assertTrue(line2.getScrollX() <= domainEndX);
        assertTrue(
                line2.getScrollX() + availableWidth
                        >= Math.floor(
                                domainEndX + Layout.getDesiredWidth(domain, line2.getPaint())));
    }
}
