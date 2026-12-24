// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/accessibility/platform/ax_android_constants.h"

namespace ui {

const char kAXAutoCompleteTextViewClassname[] =
    "android.widget.AutoCompleteTextView";
const char kAXAbsListViewClassname[] = "android.widget.AbsListView";
const char kAXAlertDialogClassname[] = "android.app.AlertDialog";
const char kAXBannerClassname[] = "android.accessibility.role.Banner";
const char kAXBlockquoteClassname[] = "android.text.style.QuoteSpan";
const char kAXButtonClassname[] = "android.widget.Button";
const char kAXCheckBoxClassname[] = "android.widget.CheckBox";
const char kAXCheckedTextViewClassname[] = "android.widget.CheckedTextView";
const char kAXCodeClassname[] = "android.accessibility.role.Code";
const char kAXCommentClassname[] = "android.accessibility.role.Comment";
const char kAXComplementaryClassname[] =
    "android.accessibility.role.Complementary";
const char kAXCompoundButtonClassname[] = "android.widget.CompoundButton";
const char kAXContentInfoClassname[] = "android.accessibility.role.ContentInfo";
const char kAXDatePickerClassname[] = "android.widget.DatePicker";
const char kAXDeletionClassname[] = "android.accessibility.role.Deletion";
const char kAXEditTextClassname[] = "android.widget.EditText";
const char kAXEmphasisClassname[] = "android.accessibility.role.Emphasis";
const char kAXFormClassname[] = "android.accessibility.role.Form";
const char kAXGridViewClassname[] = "android.widget.GridView";
const char kAXHorizontalScrollViewClassname[] =
    "android.widget.HorizontalScrollView";
const char kAXImageClassname[] = "android.widget.Image";
const char kAXImageButtonClassname[] = "android.widget.ImageButton";
const char kAXImageViewClassname[] = "android.widget.ImageView";
const char kAXInsertionClassname[] = "android.accessibility.role.Insertion";
const char kAXListViewClassname[] = "android.widget.ListView";
const char kAXMainContentClassname[] = "android.accessibility.role.MainContent";
const char kAXMarkClassname[] = "android.accessibility.role.Mark";
const char kAXMenuItemClassname[] = "android.view.MenuItem";
const char kAXMultiAutoCompleteTextViewClassname[] =
    "android.widget.MultiAutoCompleteTextView";
const char kAXNavigationViewClassname[] =
    "com.google.android.material.navigation.NavigationView";
const char kAXNoteClassname[] = "android.accessibility.role.Note";
const char kAXPagerClassname[] = "android.support.v4.view.ViewPager";
const char kAXProgressBarClassname[] = "android.widget.ProgressBar";
const char kAXRadioButtonClassname[] = "android.widget.RadioButton";
const char kAXRadioGroupClassname[] = "android.widget.RadioGroup";
const char kAXRegionClassname[] = "android.accessibility.role.Region";
const char kAXScrollViewClassname[] = "android.widget.ScrollView";
const char kAXSearchViewClassname[] = "android.widget.SearchView";
const char kAXSectionFooterClassname[] =
    "android.accessibility.role.SectionFooter";
const char kAXSectionHeaderClassname[] =
    "android.accessibility.role.SectionHeader";
const char kAXSeekBarClassname[] = "android.widget.SeekBar";
const char kAXSpinnerClassname[] = "android.widget.Spinner";
const char kAXStrongClassname[] = "android.accessibility.role.Strong";
const char kAXSubscriptSpanClassname[] = "android.text.style.SubscriptSpan";
const char kAXSuggestionClassname[] = "android.accessibility.role.Suggestion";
const char kAXSuperscriptSpanClassname[] = "android.text.style.SuperscriptSpan";
const char kAXSwitchClassname[] = "android.widget.Switch";
const char kAXTabWidgetClassname[] = "android.widget.TabWidget";
const char kAXTermClassname[] = "android.accessibility.role.Term";
const char kAXTextViewClassname[] = "android.widget.TextView";
const char kAXTimePickerClassname[] = "android.widget.TimePicker";
const char kAXToggleButtonClassname[] = "android.widget.ToggleButton";
const char kAXViewClassname[] = "android.view.View";
const char kAXViewGroupClassname[] = "android.view.ViewGroup";
const char kAXWebViewClassname[] = "android.webkit.WebView";
const char16_t kSecurePasswordBullet = 0x2022;

// Value should match static constant View.NO_ID in android.view.View.
const int kAXAndroidInvalidViewId = -1;

// Value should match static constant in UNDEFINED_SELECTION_INDEX in
// android.view.accessibility.AccessibilityNodeInfo.
const int kAXAndroidUndefinedSelectionIndex = -1;

}  // namespace ui
