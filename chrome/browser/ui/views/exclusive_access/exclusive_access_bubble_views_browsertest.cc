// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/exclusive_access/exclusive_access_bubble_views.h"

#include <algorithm>
#include <optional>
#include <string>

#include "base/check_deref.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/case_conversion.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/rtl.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "build/buildflag.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/ui/accelerator_utils.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/exclusive_access/browser_view_exclusive_access_context.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_bubble_type.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/exclusive_access/exclusive_access_bubble_views_context.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/fullscreen_control/fullscreen_features.h"
#include "components/fullscreen_control/subtle_notification_view.h"
#include "content/public/test/browser_test.h"
#include "extensions/buildflags/buildflags.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/l10n/test/scoped_application_locale.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/animation/slide_animation.h"
#include "ui/gfx/text_elider.h"
#include "ui/strings/grit/ui_strings.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/label.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view_observer.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/profiles/profile.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#endif

namespace {

enum UserGoal {
  kExitFullscreen = 0,
  kExitPointerLock = 1,
  kExitFullscreenAndSeeDownload = 2,
  kSeeDownload = 3,
};

enum Shortcut {
  kPressEsc = 0,
  kPressAndHoldEsc = 1,
  kAccelerator = 2,
};

struct InstructionTextTestCase {
  std::string test_name;
  ExclusiveAccessBubbleType type;
  UserGoal goal;
  Shortcut shortcut;
  bool enable_feature = false;
};

std::u16string GetUserGoalText(UserGoal goal) {
  switch (goal) {
    case kExitFullscreen:
      return u"To exit full screen";
    case kExitPointerLock:
      return u"To show your cursor";
    case kExitFullscreenAndSeeDownload:
      return u"To exit full screen and see download";
    case kSeeDownload:
      return u"Download started. To see it";
    default:
      return u"";
  }
}

std::u16string GetEscShortcutString(bool press_and_hold) {
  std::u16string esc = u"Esc";
#if BUILDFLAG(IS_MAC)
  esc = u"esc";
#endif

  return (press_and_hold ? u"press and hold |" : u"press |") + esc + u"|";
}

class TestBubbleViewsContext final : public ExclusiveAccessBubbleViewsContext {
 public:
  explicit TestBubbleViewsContext(ExclusiveAccessBubbleViewsContext* context)
      : context_(CHECK_DEREF(context)) {}

  void set_client_width(int width) { client_width_ = width; }

  ExclusiveAccessManager* GetExclusiveAccessManager() override {
    return context_->GetExclusiveAccessManager();
  }
  ui::AcceleratorProvider* GetAcceleratorProvider() override {
    return context_->GetAcceleratorProvider();
  }
  gfx::NativeView GetBubbleParentView() const override {
    return context_->GetBubbleParentView();
  }
  gfx::Rect GetClientAreaBoundsInScreen() const override {
    gfx::Rect bounds = context_->GetClientAreaBoundsInScreen();
    if (client_width_) {
      bounds.set_width(*client_width_);
    }
    return bounds;
  }
  bool IsImmersiveModeEnabled() const override {
    return context_->IsImmersiveModeEnabled();
  }
  gfx::Rect GetTopContainerBoundsInScreen() override {
    return context_->GetTopContainerBoundsInScreen();
  }
  void DestroyAnyExclusiveAccessBubble() override {
    context_->DestroyAnyExclusiveAccessBubble();
  }

 private:
  const raw_ref<ExclusiveAccessBubbleViewsContext> context_;
  std::optional<int> client_width_;
};

class ChildViewAddedCounter : public views::ViewObserver {
 public:
  explicit ChildViewAddedCounter(views::View* view) {
    observation_.Observe(view);
  }

  size_t count() const { return count_; }
  void OnChildViewAdded(views::View* observed_view,
                        views::View* child) override {
    ++count_;
  }

 private:
  size_t count_ = 0;
  base::ScopedObservation<views::View, views::ViewObserver> observation_{this};
};

}  // namespace

class ExclusiveAccessBubbleViewsTest : public InProcessBrowserTest {
 public:
  ExclusiveAccessBubbleViewsTest() = default;

  virtual ExclusiveAccessBubbleViewsContext* GetContext() {
    return BrowserViewExclusiveAccessContext::From(browser());
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    ExclusiveAccessBubbleParams params{
        .type = EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_EXIT_INSTRUCTION};
    bubble_view_ = std::make_unique<ExclusiveAccessBubbleViews>(
        GetContext(), params, base::NullCallback());
  }

  void TearDownOnMainThread() override {
    bubble_view_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  void UpdateExclusiveAccessBubbleType(ExclusiveAccessBubbleType type,
                                       bool has_download) {
    ExclusiveAccessBubbleParams params{
        .type = type, .has_download = has_download, .force_update = true};
    bubble_view_->Update(params, base::NullCallback());
  }

  void ReshowBubbleOnUserInput() {
    bubble_view_->SetMustShowOnNextInteraction();
    bubble_view_->OnUserInput();
  }

  std::u16string GetFullscreenAcceleratorString() {
#if BUILDFLAG(IS_CHROMEOS)
    return u"Fullscreen";
#else
    ui::Accelerator accelerator;
    AcceleratorProviderForBrowser(browser())->GetAcceleratorForCommandId(
        IDC_FULLSCREEN, &accelerator);
    return accelerator.GetShortcutText();
#endif
  }

  std::u16string GetShortcutText(Shortcut shortcut) {
    switch (shortcut) {
      case kPressEsc:
        return GetEscShortcutString(false);
      case kPressAndHoldEsc:
        return GetEscShortcutString(true);
      case kAccelerator:
        return u"press |" + GetFullscreenAcceleratorString() + u"|";
      default:
        return u"";
    }
  }

  std::u16string CreateInstructionText(UserGoal goal, Shortcut shortcut) {
    return GetUserGoalText(goal) + u", " + GetShortcutText(shortcut);
  }

  std::u16string GetInstructionViewText() {
    return static_cast<SubtleNotificationView*>(bubble_view_->GetView())
        ->GetInstructionTextForTest();
  }

  SubtleNotificationView* GetSubtleNotificationView() {
    return static_cast<SubtleNotificationView*>(bubble_view_->GetView());
  }

 protected:
  std::unique_ptr<ExclusiveAccessBubbleViews> bubble_view_;
};

class ExclusiveAccessBubbleViewsInstructionTextTest
    : public ExclusiveAccessBubbleViewsTest,
      public testing::WithParamInterface<InstructionTextTestCase> {
 public:
  ExclusiveAccessBubbleViewsInstructionTextTest() {
    if (GetParam().enable_feature) {
      scoped_feature_list_.InitAndEnableFeature(
          features::kPressAndHoldEscToExitBrowserFullscreen);
    } else {
      scoped_feature_list_.InitAndDisableFeature(
          features::kPressAndHoldEscToExitBrowserFullscreen);
    }
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(ExclusiveAccessBubbleViewsInstructionTextTest,
                       UpdateViewContent) {
  const InstructionTextTestCase& test_case = GetParam();
  UpdateExclusiveAccessBubbleType(test_case.type, /*has_download=*/false);
  EXPECT_EQ(GetInstructionViewText(),
            CreateInstructionText(test_case.goal, test_case.shortcut));
}

IN_PROC_BROWSER_TEST_F(ExclusiveAccessBubbleViewsTest,
                       SubtleNotificationViewAccessibleProperties) {
  ui::AXNodeData data;
  GetSubtleNotificationView()->GetViewAccessibility().GetAccessibleNodeData(
      &data);
  EXPECT_EQ(data.role, ax::mojom::Role::kAlert);
  EXPECT_EQ(GetSubtleNotificationView()->GetViewAccessibility().GetCachedRole(),
            ax::mojom::Role::kAlert);

  GetSubtleNotificationView()->UpdateContent(u"Sample |Accessible| Text");

  data = ui::AXNodeData();
  GetSubtleNotificationView()->GetViewAccessibility().GetAccessibleNodeData(
      &data);
  EXPECT_EQ(data.GetString16Attribute(ax::mojom::StringAttribute::kName),
            u"Sample Accessible Text");
}

IN_PROC_BROWSER_TEST_F(ExclusiveAccessBubbleViewsTest,
                       ElisionMeasuresStyledKeysWithoutChangingContent) {
  auto* view = GetSubtleNotificationView();
  for (const std::u16string instruction :
       {u"example.com - press |Esc|", u"|Esc| exits example.com",
        u"example.com - press |Ctrl|+|Alt|+|Q| to exit"}) {
    SCOPED_TRACE(instruction);
    view->UpdateContent(instruction);
    const int width = view->GetPreferredSize().width();
    EXPECT_EQ(u"example.com",
              view->ElideTextToFit(u"example.com", instruction, width));
    EXPECT_NE(u"example.com",
              view->ElideTextToFit(u"example.com", instruction, width - 20));
    EXPECT_EQ(instruction, GetInstructionViewText());
  }
}

class ExclusiveAccessBubbleViewsOriginTest
    : public ExclusiveAccessBubbleViewsTest,
      public testing::WithParamInterface<ExclusiveAccessBubbleType> {
 public:
  explicit ExclusiveAccessBubbleViewsOriginTest(bool elide_origin = true) {
    scoped_feature_list_.InitWithFeatureStates(
        {{features::kFullscreenBubbleShowOrigin, true},
         {features::kFullscreenBubbleElideOrigin, elide_origin}});
  }

  TestBubbleViewsContext* GetContext() override {
    if (!context_) {
      context_.emplace(ExclusiveAccessBubbleViewsTest::GetContext());
    }
    return &*context_;
  }

  void TearDownOnMainThread() override {
    bubble_view_.reset();
    context_.reset();
    ExclusiveAccessBubbleViewsTest::TearDownOnMainThread();
  }

  ExclusiveAccessBubbleParams GetParams() {
    return {
        .origin = url::Origin::Create(GURL(
            "https://google.drivelogin.accounts.login.safeoauth.truested."
            "newsafelogin.google.com.finallargedomain.com.very-long-extended."
            "new-attack-url-eliding.facebook.com.fakedomain.com."
            "popular-domain-name.new.youtube.com.drive.com.summa.sbs/"
            "test.html")),
        .type = GetParam()};
  }

  void SetBrowserWidth(int width) {
    auto* widget =
        BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();
    widget->SetSize(
        gfx::Size(width, widget->GetWindowBoundsInScreen().height()));
    views::test::RunScheduledLayout(widget);
  }

  void ExpectNoClippedLabels(views::View* view) {
    if (auto* label = views::AsViewClass<views::Label>(view)) {
      EXPECT_FALSE(label->IsDisplayTextClipped());
      EXPECT_FALSE(label->IsDisplayTextTruncated());
    }
    for (const auto& child : view->children()) {
      ExpectNoClippedLabels(child);
    }
  }

  std::u16string GetExpectedInstruction(
      const std::optional<std::u16string>& origin,
      bool has_download = false) {
    std::u16string accelerator = l10n_util::GetStringUTF16(IDS_APP_ESC_KEY);
#if BUILDFLAG(IS_MAC)
    accelerator = base::i18n::ToLower(accelerator);
#endif
    return exclusive_access_bubble::GetInstructionTextForType(
        GetParam(), accelerator, origin, has_download,
        /*notify_overridden=*/false);
  }

  void ExpectBubbleFits() {
    auto* view = GetSubtleNotificationView();
    views::test::RunScheduledLayout(view);
    const gfx::Rect client_bounds = GetContext()->GetClientAreaBoundsInScreen();
    const gfx::Rect popup_bounds = view->GetWidget()->GetWindowBoundsInScreen();
    EXPECT_LE(view->GetPreferredSize().width(), client_bounds.width());
    EXPECT_GE(popup_bounds.x(), client_bounds.x());
    EXPECT_LE(popup_bounds.right(), client_bounds.right());
    EXPECT_EQ(view->size(), popup_bounds.size());
    ExpectNoClippedLabels(view);
  }

  void ExpectElidedOriginAndCompleteInstruction() {
    gfx::AnimationTestApi(bubble_view_->animation_for_test())
        .Step(base::TimeTicks::Now() + base::Seconds(1));
    auto* view = GetSubtleNotificationView();
    views::test::RunScheduledLayout(view);
    const std::u16string text = GetInstructionViewText();
    EXPECT_TRUE(text.starts_with(gfx::kEllipsisUTF16));
    EXPECT_TRUE(text.contains(u"summa.sbs"));
    const UserGoal goal =
        GetParam() == EXCLUSIVE_ACCESS_BUBBLE_TYPE_POINTERLOCK_EXIT_INSTRUCTION
            ? kExitPointerLock
            : kExitFullscreen;
    const Shortcut shortcut =
        GetParam() ==
                EXCLUSIVE_ACCESS_BUBBLE_TYPE_KEYBOARD_LOCK_EXIT_INSTRUCTION
            ? kPressAndHoldEsc
            : kPressEsc;
    EXPECT_TRUE(text.ends_with(CreateInstructionText(goal, shortcut)));
    ExpectBubbleFits();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::optional<TestBubbleViewsContext> context_;
};

IN_PROC_BROWSER_TEST_P(ExclusiveAccessBubbleViewsOriginTest,
                       LongOriginOnCreate) {
  SetBrowserWidth(800);
  bubble_view_ = std::make_unique<ExclusiveAccessBubbleViews>(
      GetContext(), GetParams(), base::NullCallback());
  ExpectElidedOriginAndCompleteInstruction();
}

IN_PROC_BROWSER_TEST_P(ExclusiveAccessBubbleViewsOriginTest,
                       LongOriginOnUpdateAndResize) {
  SetBrowserWidth(800);
  bubble_view_->Update(GetParams(), base::NullCallback());
  ExpectElidedOriginAndCompleteInstruction();
  const std::u16string initial_text = GetInstructionViewText();

  SetBrowserWidth(640);
  bubble_view_->RepositionIfVisible();
  ExpectElidedOriginAndCompleteInstruction();
  EXPECT_LT(GetInstructionViewText().size(), initial_text.size());

  SetBrowserWidth(800);
  bubble_view_->RepositionIfVisible();
  ExpectElidedOriginAndCompleteInstruction();
  EXPECT_EQ(GetInstructionViewText(), initial_text);
}

IN_PROC_BROWSER_TEST_P(ExclusiveAccessBubbleViewsOriginTest,
                       LongOriginAfterHiddenResize) {
  SetBrowserWidth(800);
  GetContext()->set_client_width(800);
  bubble_view_->Update(GetParams(), base::NullCallback());
  ExpectElidedOriginAndCompleteInstruction();
  const std::u16string initial_text = GetInstructionViewText();

  for (int width : {640, 800}) {
    SCOPED_TRACE(width);
    bubble_view_->HideImmediately();
    gfx::AnimationTestApi(bubble_view_->animation_for_test())
        .Step(base::TimeTicks::Now() + base::Seconds(1));
    ASSERT_FALSE(bubble_view_->IsVisible());

    GetContext()->set_client_width(width);
    bubble_view_->RepositionIfVisible();
    ASSERT_FALSE(bubble_view_->IsVisible());

    ReshowBubbleOnUserInput();
    ExpectElidedOriginAndCompleteInstruction();
    ASSERT_TRUE(bubble_view_->IsVisible());
    if (width < 800) {
      EXPECT_LT(GetInstructionViewText().size(), initial_text.size());
    } else {
      EXPECT_EQ(GetInstructionViewText(), initial_text);
    }
  }
}

IN_PROC_BROWSER_TEST_P(ExclusiveAccessBubbleViewsOriginTest,
                       ShortOriginUnchanged) {
  SetBrowserWidth(800);
  auto params = GetParams();
  bubble_view_->Update(params, base::NullCallback());
  ExpectElidedOriginAndCompleteInstruction();
  params.origin = url::Origin::Create(GURL("https://example.com"));
  bubble_view_->Update(params, base::NullCallback());
  EXPECT_TRUE(GetInstructionViewText().starts_with(u"example.com"));
  EXPECT_FALSE(GetInstructionViewText().contains(gfx::kEllipsisUTF16));
}

IN_PROC_BROWSER_TEST_P(ExclusiveAccessBubbleViewsOriginTest,
                       UpdatesContentOnceAndReusesItOnReposition) {
  SetBrowserWidth(800);
  auto* instruction_view =
      GetSubtleNotificationView()->children().front().get();
  ChildViewAddedCounter counter(instruction_view);
  bubble_view_->Update(GetParams(), base::NullCallback());
  ExpectElidedOriginAndCompleteInstruction();
  const size_t child_count = instruction_view->children().size();
  EXPECT_EQ(child_count, counter.count());

  auto* widget = BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();
  gfx::Size size = widget->GetWindowBoundsInScreen().size();
  size.Enlarge(0, 40);
  widget->SetSize(size);
  views::test::RunScheduledLayout(widget);
  bubble_view_->RepositionIfVisible();
  EXPECT_EQ(child_count, counter.count());
}

IN_PROC_BROWSER_TEST_P(ExclusiveAccessBubbleViewsOriginTest,
                       OmitsOriginWhenItCannotFitMeaningfully) {
  const std::u16string no_origin = GetExpectedInstruction(std::nullopt);
  SubtleNotificationView measurement_view;
  measurement_view.UpdateContent(no_origin);
  const int instruction_width = measurement_view.GetPreferredSize().width();

  // The fake client bounds bypass the browser window's minimum width.
  GetContext()->set_client_width(instruction_width);
  bubble_view_->Update(GetParams(), base::NullCallback());
  EXPECT_EQ(no_origin, GetInstructionViewText());
  ExpectBubbleFits();

  const struct {
    const char* url;
    const char16_t* misleading_suffix;
  } test_cases[] = {
      {"https://accounts.evilgoogle.com", u"google.com"},
      {"https://accounts.evilgoogle.blogspot.com", u"blogspot.com"},
      {"https://192.168.10.10:8443", u"10.10:8443"},
  };
  for (const auto& test_case : test_cases) {
    const std::u16string partial_domain =
        std::u16string(gfx::kEllipsisUTF16) + test_case.misleading_suffix;
    measurement_view.UpdateContent(GetExpectedInstruction(partial_domain));
    GetContext()->set_client_width(measurement_view.GetPreferredSize().width());
    auto params = GetParams();
    params.origin = url::Origin::Create(GURL(test_case.url));
    bubble_view_->Update(params, base::NullCallback());
    EXPECT_EQ(no_origin, GetInstructionViewText()) << test_case.url;
    ExpectBubbleFits();
  }
}

IN_PROC_BROWSER_TEST_P(ExclusiveAccessBubbleViewsOriginTest,
                       ZeroClientWidthSkipsElision) {
  GetContext()->set_client_width(0);
  auto params = GetParams();
  bubble_view_->Update(params, base::NullCallback());
  EXPECT_EQ(GetExpectedInstruction(base::UTF8ToUTF16(params.origin.host())),
            GetInstructionViewText());

  params.origin = url::Origin::Create(GURL("https://example.com"));
  bubble_view_->Update(params, base::NullCallback());
  EXPECT_EQ(GetExpectedInstruction(u"example.com"), GetInstructionViewText());
}

IN_PROC_BROWSER_TEST_P(ExclusiveAccessBubbleViewsOriginTest,
                       DownloadWithLongOrigin) {
  // Download notices with an origin are wider than regular exit notices; size
  // the client area so an elided origin with the registrable domain fits
  // regardless of platform font metrics while still eliding the full host.
  const std::u16string sample_elided_origin =
      std::u16string(gfx::kEllipsisUTF16) + u"com.summa.sbs";
  SubtleNotificationView measurement_view;
  measurement_view.UpdateContent(
      GetExpectedInstruction(sample_elided_origin, /*has_download=*/true));
  const int width = std::max(800, measurement_view.GetPreferredSize().width());
  SetBrowserWidth(width);
  GetContext()->set_client_width(width);

  auto params = GetParams();
  params.has_download = true;
  bubble_view_ = std::make_unique<ExclusiveAccessBubbleViews>(
      GetContext(), params, base::NullCallback());
  if (GetParam() == EXCLUSIVE_ACCESS_BUBBLE_TYPE_POINTERLOCK_EXIT_INSTRUCTION) {
    EXPECT_EQ(GetExpectedInstruction(std::nullopt, /*has_download=*/true),
              GetInstructionViewText());
  } else {
    const std::u16string text = GetInstructionViewText();
    EXPECT_TRUE(text.starts_with(gfx::kEllipsisUTF16));
    EXPECT_TRUE(text.contains(u"summa.sbs"));
    EXPECT_TRUE(text.ends_with(
        GetExpectedInstruction(std::nullopt, /*has_download=*/true)));
  }
  ExpectBubbleFits();
}

IN_PROC_BROWSER_TEST_P(ExclusiveAccessBubbleViewsOriginTest,
                       LongOriginInRtlLocale) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  auto& resource_bundle = ui::ResourceBundle::GetSharedInstance();
  // Browser startup can leave the preferred locale empty. Give the scoped
  // locale helper an explicit resource locale to restore.
  const std::string original_locale =
      l10n_util::GetApplicationLocale(std::string(), /*set_icu_locale=*/false);
  ASSERT_EQ(original_locale,
            resource_bundle.ReloadLocaleResources(original_locale));
  const std::u16string original_cancel =
      resource_bundle.GetLocalizedString(IDS_APP_CANCEL);
  ui::test::ScopedApplicationLocale scoped_locale(
      base::i18n::GetKnownLanguageTag("ar"));
  ASSERT_TRUE(base::i18n::IsRTL());
  ASSERT_NE(original_cancel,
            resource_bundle.GetLocalizedString(IDS_APP_CANCEL));
  SetBrowserWidth(800);
  auto params = GetParams();
  const std::u16string origin = base::UTF8ToUTF16(params.origin.host());
  const std::u16string full_instruction = GetExpectedInstruction(origin);
  const size_t origin_start = full_instruction.find(origin);
  ASSERT_NE(std::u16string::npos, origin_start);

  bubble_view_->Update(params, base::NullCallback());
  const std::u16string text = GetInstructionViewText();
  EXPECT_TRUE(text.contains(gfx::kEllipsisUTF16));
  EXPECT_TRUE(text.contains(u"summa.sbs"));
  EXPECT_TRUE(text.starts_with(full_instruction.substr(0, origin_start)));
  EXPECT_TRUE(
      text.ends_with(full_instruction.substr(origin_start + origin.size())));
  ExpectBubbleFits();
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
IN_PROC_BROWSER_TEST_P(ExclusiveAccessBubbleViewsOriginTest,
                       LongExtensionIdentity) {
  SetBrowserWidth(800);
  const std::string name = std::string(150, 'a') + " Sample Extension";
  auto extension = extensions::ExtensionBuilder(name).Build();
  extensions::ExtensionRegistry::Get(browser()->GetProfile())
      ->AddEnabled(extension);
  auto params = GetParams();
  params.origin = url::Origin::Create(extension->url());
  bubble_view_->Update(params, base::NullCallback());
  const std::u16string text = GetInstructionViewText();
  EXPECT_FALSE(text.contains(base::UTF8ToUTF16(name)));
  EXPECT_TRUE(text.contains(gfx::kEllipsisUTF16));
  EXPECT_TRUE(text.ends_with(GetExpectedInstruction(std::nullopt)));
  ExpectBubbleFits();
}
#endif

class ExclusiveAccessBubbleViewsOriginElisionDisabledTest
    : public ExclusiveAccessBubbleViewsOriginTest {
 public:
  ExclusiveAccessBubbleViewsOriginElisionDisabledTest()
      : ExclusiveAccessBubbleViewsOriginTest(/*elide_origin=*/false) {}
};

IN_PROC_BROWSER_TEST_P(ExclusiveAccessBubbleViewsOriginElisionDisabledTest,
                       ElisionDisabled) {
  SetBrowserWidth(800);
  auto params = GetParams();
  bubble_view_ = std::make_unique<ExclusiveAccessBubbleViews>(
      GetContext(), params, base::NullCallback());
  const std::u16string full_text = GetInstructionViewText();
  EXPECT_TRUE(full_text.starts_with(base::UTF8ToUTF16(params.origin.host())));
  EXPECT_FALSE(full_text.contains(gfx::kEllipsisUTF16));
  EXPECT_GT(GetSubtleNotificationView()->GetPreferredSize().width(),
            GetContext()->GetClientAreaBoundsInScreen().width());

  params.force_update = true;
  bubble_view_->Update(params, base::NullCallback());
  EXPECT_EQ(GetInstructionViewText(), full_text);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ExclusiveAccessBubbleViewsOriginTest,
    testing::Values(
        EXCLUSIVE_ACCESS_BUBBLE_TYPE_POINTERLOCK_EXIT_INSTRUCTION,
        EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_EXIT_INSTRUCTION,
        EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_POINTERLOCK_EXIT_INSTRUCTION,
        EXCLUSIVE_ACCESS_BUBBLE_TYPE_KEYBOARD_LOCK_EXIT_INSTRUCTION));

INSTANTIATE_TEST_SUITE_P(
    All,
    ExclusiveAccessBubbleViewsOriginElisionDisabledTest,
    testing::Values(
        EXCLUSIVE_ACCESS_BUBBLE_TYPE_POINTERLOCK_EXIT_INSTRUCTION,
        EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_EXIT_INSTRUCTION,
        EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_POINTERLOCK_EXIT_INSTRUCTION,
        EXCLUSIVE_ACCESS_BUBBLE_TYPE_KEYBOARD_LOCK_EXIT_INSTRUCTION));

// Tests where the bubble is updated once with the specified type.
INSTANTIATE_TEST_SUITE_P(
    /* no label */,
    ExclusiveAccessBubbleViewsInstructionTextTest,
    testing::ValuesIn<InstructionTextTestCase>({
        {"tabFullscreen",
         EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_EXIT_INSTRUCTION,
         UserGoal::kExitFullscreen, Shortcut::kPressEsc, false},
        {"tabFullscreenAndPointerLock",
         EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_POINTERLOCK_EXIT_INSTRUCTION,
         UserGoal::kExitFullscreen, Shortcut::kPressEsc, false},
        {"pointerLock",
         EXCLUSIVE_ACCESS_BUBBLE_TYPE_POINTERLOCK_EXIT_INSTRUCTION,
         UserGoal::kExitPointerLock, Shortcut::kPressEsc, false},
        {"tabFullscreenAndKeyboardLock",
         EXCLUSIVE_ACCESS_BUBBLE_TYPE_KEYBOARD_LOCK_EXIT_INSTRUCTION,
         UserGoal::kExitFullscreen, Shortcut::kPressAndHoldEsc, false},
        {"browserFullscreen",
         EXCLUSIVE_ACCESS_BUBBLE_TYPE_BROWSER_FULLSCREEN_EXIT_INSTRUCTION,
         UserGoal::kExitFullscreen, Shortcut::kAccelerator, false},
        {"extensionInitiatedBrowserFullscreen",
         EXCLUSIVE_ACCESS_BUBBLE_TYPE_EXTENSION_FULLSCREEN_EXIT_INSTRUCTION,
         UserGoal::kExitFullscreen, Shortcut::kAccelerator, false},
        {"tabFullscreen_EnablePressAndHoldEsc",
         EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_EXIT_INSTRUCTION,
         UserGoal::kExitFullscreen, Shortcut::kPressEsc, true},
        {"tabFullscreenAndPointerLock_EnablePressAndHoldEsc",
         EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_POINTERLOCK_EXIT_INSTRUCTION,
         UserGoal::kExitFullscreen, Shortcut::kPressEsc, true},
        {"pointerLock_EnablePressAndHoldEsc",
         EXCLUSIVE_ACCESS_BUBBLE_TYPE_POINTERLOCK_EXIT_INSTRUCTION,
         UserGoal::kExitPointerLock, Shortcut::kPressEsc, true},
        {"tabFullscreenAndKeyboardLock_EnablePressAndHoldEsc",
         EXCLUSIVE_ACCESS_BUBBLE_TYPE_KEYBOARD_LOCK_EXIT_INSTRUCTION,
         UserGoal::kExitFullscreen, Shortcut::kPressAndHoldEsc, true},
        {"browserFullscreen_EnablePressAndHoldEsc",
         EXCLUSIVE_ACCESS_BUBBLE_TYPE_BROWSER_FULLSCREEN_EXIT_INSTRUCTION,
         UserGoal::kExitFullscreen, Shortcut::kPressAndHoldEsc, true},
        {"extensionInitiatedBrowserFullscreen_EnablePressAndHoldEsc",
         EXCLUSIVE_ACCESS_BUBBLE_TYPE_EXTENSION_FULLSCREEN_EXIT_INSTRUCTION,
         UserGoal::kExitFullscreen, Shortcut::kPressAndHoldEsc, true},
    }),
    [](const testing::TestParamInfo<
        ExclusiveAccessBubbleViewsInstructionTextTest::ParamType>& info) {
      return info.param.test_name;
    });

// Tests the creation of a has_download, non-overriding notification.
IN_PROC_BROWSER_TEST_F(ExclusiveAccessBubbleViewsTest, CreateForDownload) {
  ExclusiveAccessBubbleParams params{.type = EXCLUSIVE_ACCESS_BUBBLE_TYPE_NONE,
                                     .has_download = true};
  bubble_view_ = std::make_unique<ExclusiveAccessBubbleViews>(
      GetContext(), params, base::NullCallback());
  EXPECT_TRUE(base::StartsWith(
      GetInstructionViewText(),
      CreateInstructionText(UserGoal::kSeeDownload, Shortcut::kPressEsc)));
}

// Tests the updating of a has_download, non-overriding notification with a
// second one of the same.
IN_PROC_BROWSER_TEST_F(ExclusiveAccessBubbleViewsTest,
                       CreateForDownloadUpdateForDownload) {
  ExclusiveAccessBubbleParams params{.type = EXCLUSIVE_ACCESS_BUBBLE_TYPE_NONE,
                                     .has_download = true};
  bubble_view_ = std::make_unique<ExclusiveAccessBubbleViews>(
      GetContext(), params, base::NullCallback());
  UpdateExclusiveAccessBubbleType(EXCLUSIVE_ACCESS_BUBBLE_TYPE_NONE,
                                  /*has_download=*/true);
  EXPECT_TRUE(base::StartsWith(
      GetInstructionViewText(),
      CreateInstructionText(UserGoal::kSeeDownload, Shortcut::kPressEsc)));
}

IN_PROC_BROWSER_TEST_F(ExclusiveAccessBubbleViewsTest,
                       DownloadNotificationPreservesOrigin) {
  const url::Origin origin = url::Origin::Create(GURL("https://example.com"));
  bubble_view_->Update(
      {.origin = origin,
       .type = EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_EXIT_INSTRUCTION,
       .force_update = true},
      base::NullCallback());
  ASSERT_TRUE(GetInstructionViewText().contains(u"example.com"));

  // A download starting right after fullscreen entry must keep the site origin
  // in the combined exit-and-download notice (crbug.com/566861756).
  bubble_view_->Update({.has_download = true, .force_update = true},
                       base::NullCallback());
  EXPECT_TRUE(GetInstructionViewText().contains(u"example.com"));
  EXPECT_TRUE(GetInstructionViewText().contains(u"is in full screen"));
  EXPECT_TRUE(GetInstructionViewText().contains(u"see download"));

  // Adopting fresh non-opaque origin and type passed by
  // DownloadDisplayController updates a reused bubble to the current fullscreen
  // site.
  const url::Origin other_origin =
      url::Origin::Create(GURL("https://other.test"));
  bubble_view_->Update(
      {.origin = other_origin,
       .type = EXCLUSIVE_ACCESS_BUBBLE_TYPE_KEYBOARD_LOCK_EXIT_INSTRUCTION,
       .has_download = true,
       .force_update = true},
      base::NullCallback());
  EXPECT_TRUE(GetInstructionViewText().contains(u"other.test"));
  EXPECT_TRUE(GetInstructionViewText().contains(u"is in full screen"));
  EXPECT_TRUE(GetInstructionViewText().contains(u"press and hold"));

  // A download notice with a type replaces the origin too, even with an opaque
  // one such as a data: URL in fullscreen.
  bubble_view_->Update(
      {.type = EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_EXIT_INSTRUCTION,
       .has_download = true,
       .force_update = true},
      base::NullCallback());
  const std::u16string no_origin_text = CreateInstructionText(
      UserGoal::kExitFullscreenAndSeeDownload, Shortcut::kPressEsc);
  EXPECT_EQ(no_origin_text, GetInstructionViewText());

  // A download notice without a type keeps the type and origin even if it
  // names an origin, as it does for a silent pointer lock in browser
  // fullscreen.
  bubble_view_->Update(
      {.origin = origin, .has_download = true, .force_update = true},
      base::NullCallback());
  EXPECT_EQ(no_origin_text, GetInstructionViewText());
}

// Tests updating the bubble first with the type, then a second time for a
// download notification.
using ExclusiveAccessBubbleViewsTestWithDownload =
    ExclusiveAccessBubbleViewsInstructionTextTest;
IN_PROC_BROWSER_TEST_P(ExclusiveAccessBubbleViewsTestWithDownload,
                       UpdateViewContentThenDownload) {
  const InstructionTextTestCase& test_case = GetParam();
  UpdateExclusiveAccessBubbleType(test_case.type, /*has_download=*/false);
  // Download notifications pass the type NONE.
  UpdateExclusiveAccessBubbleType(EXCLUSIVE_ACCESS_BUBBLE_TYPE_NONE,
                                  /*has_download=*/true);
  EXPECT_EQ(GetInstructionViewText(),
            CreateInstructionText(test_case.goal, test_case.shortcut));
}

// Tests the above but with the Update() calls coming in the other order.
IN_PROC_BROWSER_TEST_P(ExclusiveAccessBubbleViewsTestWithDownload,
                       UpdateViewContentAfterDownload) {
  const InstructionTextTestCase& test_case = GetParam();
  // Update it for a download.
  UpdateExclusiveAccessBubbleType(EXCLUSIVE_ACCESS_BUBBLE_TYPE_NONE,
                                  /*has_download=*/true);
  // A subsequent Update() call with the test-specified type.
  UpdateExclusiveAccessBubbleType(test_case.type, /*has_download=*/false);
  EXPECT_EQ(GetInstructionViewText(),
            CreateInstructionText(test_case.goal, test_case.shortcut));
}

INSTANTIATE_TEST_SUITE_P(
    /* no label */,
    ExclusiveAccessBubbleViewsTestWithDownload,
    testing::ValuesIn<InstructionTextTestCase>({
        {"tabFullscreenSeeDownload",
         EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_EXIT_INSTRUCTION,
         UserGoal::kExitFullscreenAndSeeDownload, Shortcut::kPressEsc, false},
        {"browserFullscreenSeeDownload",
         EXCLUSIVE_ACCESS_BUBBLE_TYPE_BROWSER_FULLSCREEN_EXIT_INSTRUCTION,
         UserGoal::kExitFullscreenAndSeeDownload, Shortcut::kAccelerator,
         false},
        {"extensionInitiatedFullscreenSeeDownload",
         EXCLUSIVE_ACCESS_BUBBLE_TYPE_EXTENSION_FULLSCREEN_EXIT_INSTRUCTION,
         UserGoal::kExitFullscreenAndSeeDownload, Shortcut::kAccelerator,
         false},
        {"tabFullscreenSeeDownload_EnablePressAndHoldEsc",
         EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_EXIT_INSTRUCTION,
         UserGoal::kExitFullscreenAndSeeDownload, Shortcut::kPressEsc, true},
        {"browserFullscreenSeeDownload_EnablePressAndHoldEsc",
         EXCLUSIVE_ACCESS_BUBBLE_TYPE_BROWSER_FULLSCREEN_EXIT_INSTRUCTION,
         UserGoal::kExitFullscreenAndSeeDownload, Shortcut::kPressAndHoldEsc,
         true},
        {"extensionInitiatedFullscreenSeeDownload_EnablePressAndHoldEsc",
         EXCLUSIVE_ACCESS_BUBBLE_TYPE_EXTENSION_FULLSCREEN_EXIT_INSTRUCTION,
         UserGoal::kExitFullscreenAndSeeDownload, Shortcut::kPressAndHoldEsc,
         true},
    }),
    [](const testing::TestParamInfo<
        ExclusiveAccessBubbleViewsTestWithDownload::ParamType>& info) {
      return info.param.test_name;
    });
