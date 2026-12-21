// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/android/modal_dialog_wrapper.h"

#include <utility>
#include <vector>

#include "base/android/jni_array.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/test/bind.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/android/bubble_anchor.h"
#include "ui/android/fake_modal_dialog_manager_bridge.h"
#include "ui/android/window_android.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_provider_key.h"
#include "ui/color/color_provider_manager.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_rep.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/strings/grit/ui_strings.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "ui/android/ui_javatest_jni_headers/FakeBubbleManager_jni.h"

namespace ui {

namespace {
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kCheckboxId);
// Icons used in tests below.
constexpr int kIconDim = 24;
const gfx::PathElement kTestIconPath[] = {
    // A 16x16 canvas.
    gfx::CANVAS_DIMENSIONS,
    16,
    // A square path.
    gfx::MOVE_TO,
    0,
    0,
    gfx::LINE_TO,
    16,
    0,
    gfx::LINE_TO,
    16,
    16,
    gfx::LINE_TO,
    0,
    16,
    gfx::CLOSE,
};
const gfx::VectorIconRep kTestIconReps[] = {
    {.path = kTestIconPath},
};
const gfx::VectorIcon kTestIcon(kTestIconReps,
                                std::size(kTestIconReps),
                                "test_icon");

ui::ImageModel CreateBitmapImage(SkColor color) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(kIconDim, kIconDim);
  bitmap.eraseColor(color);
  return ui::ImageModel::FromImage(gfx::Image::CreateFrom1xBitmap(bitmap));
}

class ScopedFakeBubbleManager {
 public:
  explicit ScopedFakeBubbleManager(WindowAndroid* window) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    j_fake_ =
        Java_FakeBubbleManager_createAndAttach(env, window->GetJavaObject());
  }

  ScopedFakeBubbleManager(const ScopedFakeBubbleManager&) = delete;
  ScopedFakeBubbleManager& operator=(const ScopedFakeBubbleManager&) = delete;

  ~ScopedFakeBubbleManager() {
    Java_FakeBubbleManager_destroy(jni_zero::AttachCurrentThread(), j_fake_);
  }

  void SetDismissSynchronouslyOnShow(bool dismiss_synchronously) {
    Java_FakeBubbleManager_setDismissSynchronouslyOnShow(
        jni_zero::AttachCurrentThread(), j_fake_, dismiss_synchronously);
  }

  bool IsShowing() const {
    return Java_FakeBubbleManager_isShowing(jni_zero::AttachCurrentThread(),
                                            j_fake_);
  }

  int GetActiveBubbleCount() const {
    return Java_FakeBubbleManager_getActiveBubbleCount(
        jni_zero::AttachCurrentThread(), j_fake_);
  }

  int GetShowCount() const {
    return Java_FakeBubbleManager_getShowCount(jni_zero::AttachCurrentThread(),
                                               j_fake_);
  }

  BubbleAnchorSlot GetAnchorSlot() const {
    return static_cast<BubbleAnchorSlot>(Java_FakeBubbleManager_getAnchorSlot(
        jni_zero::AttachCurrentThread(), j_fake_));
  }

  bool HasAnchorWindowRectDp() const {
    return Java_FakeBubbleManager_hasAnchorWindowRectDp(
        jni_zero::AttachCurrentThread(), j_fake_);
  }

  gfx::Rect GetAnchorWindowRectDp() const {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    jni_zero::ScopedJavaLocalRef<jintArray> j_rect =
        Java_FakeBubbleManager_getAnchorWindowRectDp(env, j_fake_);
    std::vector<int> coords;
    base::android::JavaIntArrayToIntVector(env, j_rect, &coords);
    if (coords.size() != 4) {
      return gfx::Rect();
    }
    return gfx::Rect(coords[0], coords[1], coords[2] - coords[0],
                     coords[3] - coords[1]);
  }

  bool GetCancelOnTouchOutside() const {
    return Java_FakeBubbleManager_getCancelOnTouchOutside(
        jni_zero::AttachCurrentThread(), j_fake_);
  }

  bool ShouldDismissOnNarrowResize() const {
    return Java_FakeBubbleManager_shouldDismissOnNarrowResize(
        jni_zero::AttachCurrentThread(), j_fake_);
  }

  bool IsTabScoped() const {
    return Java_FakeBubbleManager_isTabScoped(jni_zero::AttachCurrentThread(),
                                              j_fake_);
  }

  void ClickPositiveButton() {
    Java_FakeBubbleManager_clickPositiveButton(jni_zero::AttachCurrentThread(),
                                               j_fake_);
  }

  void ClickNegativeButton() {
    Java_FakeBubbleManager_clickNegativeButton(jni_zero::AttachCurrentThread(),
                                               j_fake_);
  }

  void Dismiss(ModalDialogWrapper::DismissalCause cause) {
    Java_FakeBubbleManager_dismiss(jni_zero::AttachCurrentThread(), j_fake_,
                                   static_cast<int>(cause));
  }

  ModalDialogWrapper::DismissalCause GetLastDismissalCause() const {
    return static_cast<ModalDialogWrapper::DismissalCause>(
        Java_FakeBubbleManager_getLastDismissalCause(
            jni_zero::AttachCurrentThread(), j_fake_));
  }

 private:
  jni_zero::ScopedJavaGlobalRef<JFakeBubbleManager> j_fake_;
};

}  // namespace

class ModalDialogWrapperTest : public testing::Test {
 protected:
  // Test helper class to build a DialogModel with a fluent interface.
  class DialogModelBuilder {
   public:
    explicit DialogModelBuilder(bool* dialog_destroyed_flag)
        : dialog_destroyed_flag_(dialog_destroyed_flag) {}

    DialogModelBuilder& WithOkButton(
        base::OnceClosure callback,
        std::optional<ui::ButtonStyle> style = std::nullopt) {
      ok_callback_ = std::move(callback);
      ok_button_style_ = style;
      return *this;
    }

    DialogModelBuilder& WithCancelButton(
        base::OnceClosure callback,
        std::optional<ui::ButtonStyle> style = std::nullopt) {
      has_cancel_button_ = true;
      cancel_callback_ = std::move(callback);
      cancel_button_style_ = style;
      return *this;
    }

    DialogModelBuilder& WithCloseAction(base::OnceClosure callback) {
      close_callback_ = std::move(callback);
      return *this;
    }

    DialogModelBuilder& DisableCloseOnDeactivate() {
      disable_close_on_deactivate_ = true;
      return *this;
    }

    DialogModelBuilder& OverrideDefaultButton(
        mojom::DialogButton override_button) {
      override_button_ = override_button;
      return *this;
    }

    DialogModelBuilder& WithParagraphs(
        const std::vector<std::u16string>& paragraphs) {
      paragraphs_ = paragraphs;
      return *this;
    }

    DialogModelBuilder& WithCheckbox(bool is_checked) {
      has_checkbox_ = true;
      checkbox_is_checked_ = is_checked;
      return *this;
    }

    DialogModelBuilder& WithIcon(ui::ImageModel icon) {
      icon_ = std::move(icon);
      return *this;
    }

    DialogModelBuilder& AddMenuItem(ui::ImageModel icon,
                                    const std::u16string& label) {
      menu_items_.emplace_back(std::move(icon), label, base::DoNothing());
      return *this;
    }

    DialogModelBuilder& AddMenuItemWithCallback(
        ui::ImageModel icon,
        const std::u16string& label,
        base::RepeatingClosure callback) {
      menu_items_.emplace_back(std::move(icon), label, std::move(callback));
      return *this;
    }

    std::unique_ptr<ui::DialogModel> Build() {
      ui::DialogModel::Builder dialog_builder;
      dialog_builder.SetTitle(u"title");

      if (icon_) {
        dialog_builder.SetIcon(*icon_);
      }

      for (const auto& paragraph_text : paragraphs_) {
        dialog_builder.AddParagraph(ui::DialogModelLabel(paragraph_text));
      }

      for (auto& item : menu_items_) {
        dialog_builder.AddMenuItem(
            std::move(std::get<0>(item)), std::get<1>(item),
            base::BindRepeating([](base::RepeatingClosure callback,
                                   int event_flags) { callback.Run(); },
                                std::move(std::get<2>(item))));
      }

      if (has_checkbox_) {
        dialog_builder.AddCheckbox(
            kCheckboxId, ui::DialogModelLabel(u"checkbox label"),
            ui::DialogModelCheckbox::Params().SetIsChecked(
                checkbox_is_checked_));
      }

      ui::DialogModel::Button::Params ok_params;
      ok_params.SetLabel(u"ok");
      if (ok_button_style_) {
        ok_params.SetStyle(*ok_button_style_);
      }
      dialog_builder.AddOkButton(std::move(ok_callback_), ok_params);

      if (has_cancel_button_) {
        ui::DialogModel::Button::Params cancel_params;
        cancel_params.SetLabel(u"cancel");
        if (cancel_button_style_) {
          cancel_params.SetStyle(*cancel_button_style_);
        }
        dialog_builder.AddCancelButton(std::move(cancel_callback_),
                                       cancel_params);
      }

      // Capture the pointer to the destruction flag by value. This prevents
      // the lambda from holding a dangling reference to the temporary builder
      // instance.
      bool* flag_ptr = dialog_destroyed_flag_;
      dialog_builder.SetCloseActionCallback(std::move(close_callback_))
          .SetDialogDestroyingCallback(
              base::BindLambdaForTesting([flag_ptr]() { *flag_ptr = true; }));

      if (override_button_) {
        dialog_builder.OverrideDefaultButton(*override_button_);
      }
      if (disable_close_on_deactivate_) {
        dialog_builder.DisableCloseOnDeactivate();
      }
      return dialog_builder.Build();
    }

   private:
    raw_ptr<bool> dialog_destroyed_flag_;

    base::OnceClosure ok_callback_ = base::DoNothing();
    std::optional<ui::ButtonStyle> ok_button_style_;

    bool has_cancel_button_ = false;
    base::OnceClosure cancel_callback_ = base::DoNothing();
    std::optional<ui::ButtonStyle> cancel_button_style_;

    base::OnceClosure close_callback_ = base::DoNothing();
    std::optional<mojom::DialogButton> override_button_;
    std::vector<std::u16string> paragraphs_ = {u"paragraph"};
    std::vector<
        std::tuple<ui::ImageModel, std::u16string, base::RepeatingClosure>>
        menu_items_;

    bool has_checkbox_ = false;
    bool checkbox_is_checked_ = false;
    bool disable_close_on_deactivate_ = false;
    std::optional<ui::ImageModel> icon_;
  };

  void SetUp() override {
    window_ = ui::WindowAndroid::CreateForTesting();
    fake_dialog_manager_ = FakeModalDialogManagerBridge::CreateForTab(
        window_->get(), /*use_empty_java_presenter=*/false);
  }

  float GetScaleFactor() {
    display::Screen* screen = display::Screen::Get();
    if (!screen || !window_ || !window_->get()) {
      return 1.0f;
    }
    return screen->GetPreferredScaleFactorForWindow(window_->get())
        .value_or(1.0f);
  }

  bool dialog_destroyed_ = false;
  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window_;
  std::unique_ptr<FakeModalDialogManagerBridge> fake_dialog_manager_;
};

TEST_F(ModalDialogWrapperTest, CallOkButton) {
  bool ok_called = false;

  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_)
          .WithOkButton(base::BindLambdaForTesting([&]() { ok_called = true; }))
          .Build();

  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());
  fake_dialog_manager_->ClickPositiveButton();

  EXPECT_TRUE(ok_called);
  EXPECT_TRUE(dialog_destroyed_);
}

TEST_F(ModalDialogWrapperTest, CallCancelButton) {
  bool ok_called = false, cancel_called = false;

  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_)
          .WithOkButton(base::BindLambdaForTesting([&]() { ok_called = true; }))
          .WithCancelButton(
              base::BindLambdaForTesting([&]() { cancel_called = true; }))
          .Build();

  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());
  fake_dialog_manager_->ClickNegativeButton();

  EXPECT_FALSE(ok_called);
  EXPECT_TRUE(cancel_called);
  EXPECT_TRUE(dialog_destroyed_);
}

TEST_F(ModalDialogWrapperTest, CloseDialogFromNative) {
  bool ok_called = false, cancel_called = false, closed = false;

  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_)
          .WithOkButton(base::BindLambdaForTesting([&]() { ok_called = true; }))
          .WithCancelButton(
              base::BindLambdaForTesting([&]() { cancel_called = true; }))
          .WithCloseAction(base::BindLambdaForTesting([&]() { closed = true; }))
          .Build();

  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());
  ModalDialogWrapper::GetDialogForTesting()->Close();

  EXPECT_FALSE(ok_called);
  EXPECT_FALSE(cancel_called);
  EXPECT_TRUE(closed);
  EXPECT_TRUE(dialog_destroyed_);
}

// Regression test for crbug.com/502262217.
TEST_F(ModalDialogWrapperTest, NoCrashOnJavaDismissAfterNativeDestroy) {
  bool ok_called = false, cancel_called = false, closed = false;

  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_)
          .WithOkButton(base::BindLambdaForTesting([&]() { ok_called = true; }))
          .WithCancelButton(
              base::BindLambdaForTesting([&]() { cancel_called = true; }))
          .WithCloseAction(base::BindLambdaForTesting([&]() { closed = true; }))
          .Build();

  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());

  ModalDialogWrapper* wrapper = ModalDialogWrapper::GetDialogForTesting();
  jni_zero::ScopedJavaGlobalRef<JModalDialogWrapper> java_obj =
      wrapper->java_obj_;

  // Destroy the native wrapper. This should clear the native pointer on the
  // Java side.
  delete wrapper;

  // Simulate the Java side dismissing the dialog.
  // 1 corresponds to DialogDismissalCause.POSITIVE_BUTTON_CLICKED.
  fake_dialog_manager_->DismissAllDialogs(1);

  // We expect no crash to occur here.
  EXPECT_FALSE(ok_called);
  EXPECT_FALSE(cancel_called);
  EXPECT_FALSE(closed);
  EXPECT_TRUE(dialog_destroyed_);
}

TEST_F(ModalDialogWrapperTest, ModalButtonsDefaultPrimaryProminent) {
  auto dialog_model = DialogModelBuilder(&dialog_destroyed_).Build();

  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());

  EXPECT_EQ(static_cast<ui::ModalDialogWrapper::ModalDialogButtonStyles>(
                fake_dialog_manager_->GetButtonStyles()),
            ui::ModalDialogWrapper::ModalDialogButtonStyles::
                kPrimaryFilledNoNegative);
  EXPECT_FALSE(dialog_destroyed_);
}

TEST_F(ModalDialogWrapperTest, ModalButtonsNoProminent) {
  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_)
          .WithOkButton(base::DoNothing(), ui::ButtonStyle::kDefault)
          .Build();

  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());

  EXPECT_EQ(static_cast<ui::ModalDialogWrapper::ModalDialogButtonStyles>(
                fake_dialog_manager_->GetButtonStyles()),
            ui::ModalDialogWrapper::ModalDialogButtonStyles::
                kPrimaryOutlineNegativeOutline);
  EXPECT_FALSE(dialog_destroyed_);
}

TEST_F(ModalDialogWrapperTest, ModalButtonsPrimaryProminentNoNegative) {
  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_)
          .WithOkButton(base::DoNothing(), ui::ButtonStyle::kProminent)
          .Build();

  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());

  EXPECT_EQ(static_cast<ui::ModalDialogWrapper::ModalDialogButtonStyles>(
                fake_dialog_manager_->GetButtonStyles()),
            ui::ModalDialogWrapper::ModalDialogButtonStyles::
                kPrimaryFilledNoNegative);
  EXPECT_FALSE(dialog_destroyed_);
}

TEST_F(ModalDialogWrapperTest, ModalButtonsPrimaryProminent) {
  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_)
          .WithOkButton(base::DoNothing(), ui::ButtonStyle::kProminent)
          .WithCancelButton(base::DoNothing())
          .Build();

  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());

  EXPECT_EQ(static_cast<ui::ModalDialogWrapper::ModalDialogButtonStyles>(
                fake_dialog_manager_->GetButtonStyles()),
            ui::ModalDialogWrapper::ModalDialogButtonStyles::
                kPrimaryFilledNegativeOutline);
  EXPECT_FALSE(dialog_destroyed_);
}

TEST_F(ModalDialogWrapperTest, ModalButtonsNegativeProminent) {
  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_)
          .WithOkButton(base::DoNothing(), ui::ButtonStyle::kDefault)
          .WithCancelButton(base::DoNothing(), ui::ButtonStyle::kProminent)
          .Build();

  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());

  EXPECT_EQ(static_cast<ui::ModalDialogWrapper::ModalDialogButtonStyles>(
                fake_dialog_manager_->GetButtonStyles()),
            ui::ModalDialogWrapper::ModalDialogButtonStyles::
                kPrimaryOutlineNegativeFilled);
  EXPECT_FALSE(dialog_destroyed_);
}

TEST_F(ModalDialogWrapperTest, ModalButtonsOverriddenNone) {
  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_)
          .WithOkButton(base::DoNothing(), ui::ButtonStyle::kProminent)
          .WithCancelButton(base::DoNothing(), ui::ButtonStyle::kProminent)
          .OverrideDefaultButton(ui::mojom::DialogButton::kNone)
          .Build();

  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());

  EXPECT_EQ(static_cast<ui::ModalDialogWrapper::ModalDialogButtonStyles>(
                fake_dialog_manager_->GetButtonStyles()),
            ui::ModalDialogWrapper::ModalDialogButtonStyles::
                kPrimaryOutlineNegativeOutline);
  EXPECT_FALSE(dialog_destroyed_);
}

TEST_F(ModalDialogWrapperTest, ModalButtonsOverriddenPositive) {
  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_)
          .WithCancelButton(base::DoNothing(), ui::ButtonStyle::kProminent)
          .OverrideDefaultButton(ui::mojom::DialogButton::kOk)
          .Build();

  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());

  EXPECT_EQ(static_cast<ui::ModalDialogWrapper::ModalDialogButtonStyles>(
                fake_dialog_manager_->GetButtonStyles()),
            ui::ModalDialogWrapper::ModalDialogButtonStyles::
                kPrimaryFilledNegativeOutline);
  EXPECT_FALSE(dialog_destroyed_);
}

TEST_F(ModalDialogWrapperTest, ModalButtonsOverriddenNegative) {
  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_)
          .WithOkButton(base::DoNothing(), ui::ButtonStyle::kProminent)
          .WithCancelButton(base::DoNothing())
          .OverrideDefaultButton(ui::mojom::DialogButton::kCancel)
          .Build();

  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());

  EXPECT_EQ(static_cast<ui::ModalDialogWrapper::ModalDialogButtonStyles>(
                fake_dialog_manager_->GetButtonStyles()),
            ui::ModalDialogWrapper::ModalDialogButtonStyles::
                kPrimaryOutlineNegativeFilled);
  EXPECT_FALSE(dialog_destroyed_);
}

// Tests that setting both OK and Cancel buttons to prominent maps to
// `kPrimaryFilledNegativeFilled`.
TEST_F(ModalDialogWrapperTest, ModalButtonsBothProminent) {
  // Note that OK button is prominent by default.
  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_)
          .WithCancelButton(base::DoNothing(), ui::ButtonStyle::kProminent)
          .Build();

  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());

  EXPECT_EQ(static_cast<ui::ModalDialogWrapper::ModalDialogButtonStyles>(
                fake_dialog_manager_->GetButtonStyles()),
            ui::ModalDialogWrapper::ModalDialogButtonStyles::
                kPrimaryFilledNegativeFilled);
  EXPECT_FALSE(dialog_destroyed_);
}

TEST_F(ModalDialogWrapperTest, ParagraphsAreSetAndReplaced) {
  std::vector<std::u16string> paragraphs = {u"This is the first paragraph.",
                                            u"This is the second paragraph."};

  auto dialog_model_1 =
      DialogModelBuilder(&dialog_destroyed_).WithParagraphs(paragraphs).Build();

  ModalDialogWrapper::ShowTabModal(std::move(dialog_model_1), window_->get());

  std::vector<std::u16string> displayed_paragraphs_1 =
      fake_dialog_manager_->GetMessageParagraphs();
  ASSERT_EQ(displayed_paragraphs_1.size(), 2u);
  EXPECT_EQ(displayed_paragraphs_1.front(), paragraphs.front());
  EXPECT_EQ(displayed_paragraphs_1.back(), paragraphs.back());

  // Remove the last element and confirm the behavior.
  paragraphs.pop_back();

  auto dialog_model_2 =
      DialogModelBuilder(&dialog_destroyed_).WithParagraphs(paragraphs).Build();

  ModalDialogWrapper::ShowTabModal(std::move(dialog_model_2), window_->get());

  std::vector<std::u16string> displayed_paragraphs_2 =
      fake_dialog_manager_->GetMessageParagraphs();
  ASSERT_EQ(displayed_paragraphs_2.size(), 1u);
  EXPECT_EQ(displayed_paragraphs_2.front(), paragraphs.front());
}

TEST_F(ModalDialogWrapperTest, ParagraphsContainReplacements) {
  // Use a vector of booleans to track the invocation of distinct callbacks.
  std::vector<bool> callbacks_called = {false, false, false};

  // In unit tests, the full resource pack isn't loaded.
  ResourceBundle::GetSharedInstance().OverrideLocaleStringResource(IDS_APP_OK,
                                                                   u"OK");
  ResourceBundle::GetSharedInstance().OverrideLocaleStringResource(
      IDS_APP_CANCEL, u"Cancel");
  ResourceBundle::GetSharedInstance().OverrideLocaleStringResource(
      IDS_APP_CLOSE, u"Close");

  // Define a template with placeholders to test that the surrounding text is
  // preserved.
  ResourceBundle::GetSharedInstance().OverrideLocaleStringResource(
      IDS_CONCAT_THREE_STRINGS_WITH_COMMA,
      u"Text before $1, middle $2 and $3 after.");

  ui::DialogModel::Builder dialog_builder;
  dialog_builder.SetTitle(u"Mixed Content Paragraph Test")
      .SetDialogDestroyingCallback(
          base::BindLambdaForTesting([&]() { dialog_destroyed_ = true; }));

  // Paragraph 0: A standard paragraph with only plain text.
  dialog_builder.AddParagraph(
      DialogModelLabel(u"This is a paragraph with no links."));

  // Paragraph 1: Contains multiple links and plain text spans to test
  // correct callback indexing across a single paragraph.
  auto replacements = std::vector<DialogModelLabel::TextReplacement>();

  // Helper lambda to create the correct callback type, avoiding ambiguity.
  auto make_callback = [&](int callback_index) -> DialogModelLabel::Callback {
    return base::BindRepeating(
        [](std::vector<bool>* callbacks, int i, const ui::Event& event) {
          (*callbacks)[i] = true;
        },
        &callbacks_called, callback_index);
  };

  const int ok_index = 0, cancel_index = 1;
  // Create first link.
  replacements.push_back(
      DialogModelLabel::CreateLink(IDS_APP_OK, make_callback(ok_index)));
  // Emphasized text (no callback).
  replacements.push_back(DialogModelLabel::CreateEmphasizedText(u"EMPHASIS"));
  // Create second link.
  replacements.push_back(
      DialogModelLabel::CreateLink(IDS_APP_CLOSE, make_callback(cancel_index)));

  dialog_builder.AddParagraph(DialogModelLabel::CreateWithReplacements(
      IDS_CONCAT_THREE_STRINGS_WITH_COMMA, std::move(replacements)));

  // Paragraph 2: An empty paragraph to test this edge case.
  dialog_builder.AddParagraph(DialogModelLabel(u""));

  // Paragraph 3: A trailing plain text paragraph to ensure correct handling
  // after paragraphs with links and empty ones.
  dialog_builder.AddParagraph(
      DialogModelLabel(u"This is a final plain paragraph."));

  auto dialog_model = dialog_builder.Build();

  // Trigger Dialog.
  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());

  // Verify the paragraphs text.
  std::vector<std::u16string> displayed_paragraphs =
      fake_dialog_manager_->GetMessageParagraphs();
  ASSERT_EQ(displayed_paragraphs.size(), 4u);
  EXPECT_EQ(displayed_paragraphs[0], u"This is a paragraph with no links.");
  EXPECT_EQ(displayed_paragraphs[1],
            u"Text before OK, middle EMPHASIS and Close after.");
  EXPECT_EQ(displayed_paragraphs[2], u"");
  EXPECT_EQ(displayed_paragraphs[3], u"This is a final plain paragraph.");

  // Simulate link clicks.
  EXPECT_FALSE(callbacks_called[ok_index]);
  EXPECT_FALSE(callbacks_called[cancel_index]);

  // Click the first link ("OK").
  fake_dialog_manager_->ClickLinkInMessageParagraphs(ok_index);
  EXPECT_TRUE(callbacks_called[ok_index]);
  EXPECT_FALSE(callbacks_called[cancel_index]);

  // Click the last link ("Close").
  fake_dialog_manager_->ClickLinkInMessageParagraphs(cancel_index);
  EXPECT_TRUE(callbacks_called[ok_index]);
  EXPECT_TRUE(callbacks_called[cancel_index]);
}

TEST_F(ModalDialogWrapperTest, Checkbox_InitialStateUnchecked) {
  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_).WithCheckbox(false).Build();
  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());

  EXPECT_FALSE(fake_dialog_manager_->IsCheckboxChecked());
}

TEST_F(ModalDialogWrapperTest, Checkbox_InitialStateChecked) {
  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_).WithCheckbox(true).Build();
  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());

  EXPECT_TRUE(fake_dialog_manager_->IsCheckboxChecked());
}

TEST_F(ModalDialogWrapperTest, Checkbox_StateSynchronizedAfterToggle) {
  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_).WithCheckbox(false).Build();
  // Get a raw pointer to the model before it's moved.
  auto* dialog_model_ptr = dialog_model.get();

  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());

  // Verify initial state.
  EXPECT_FALSE(fake_dialog_manager_->IsCheckboxChecked());
  EXPECT_FALSE(
      dialog_model_ptr->GetCheckboxByUniqueId(kCheckboxId)->is_checked());

  // Simulate a UI click on the checkbox.
  fake_dialog_manager_->ToggleCheckbox();

  // Verify both the Java model (via fake manager) and C++ model are updated.
  EXPECT_TRUE(fake_dialog_manager_->IsCheckboxChecked());
  EXPECT_TRUE(
      dialog_model_ptr->GetCheckboxByUniqueId(kCheckboxId)->is_checked());

  // Toggle it back.
  fake_dialog_manager_->ToggleCheckbox();

  EXPECT_FALSE(fake_dialog_manager_->IsCheckboxChecked());
  EXPECT_FALSE(
      dialog_model_ptr->GetCheckboxByUniqueId(kCheckboxId)->is_checked());
}

TEST_F(ModalDialogWrapperTest, TitleIcon_ShowsVectorIcon) {
  auto icon =
      ui::ImageModel::FromVectorIcon(kTestIcon, SK_ColorBLACK, kIconDim);

  // Convert icon to bitmap for comparison.
  ui::ColorProvider color_provider;
  color_provider.GenerateColorMapForTesting();
  float scale = GetScaleFactor();
  const SkBitmap expected_bitmap =
      icon.Rasterize(&color_provider).GetRepresentation(scale).GetBitmap();

  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_).WithIcon(std::move(icon)).Build();

  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());

  SkBitmap actual_bitmap = fake_dialog_manager_->GetTitleIcon();

  EXPECT_TRUE(gfx::test::AreBitmapsEqual(expected_bitmap, actual_bitmap));
  EXPECT_FALSE(dialog_destroyed_);
}

TEST_F(ModalDialogWrapperTest, TitleIcon_ShowsGfxImage) {
  auto icon = CreateBitmapImage(SK_ColorGREEN);
  ui::ColorProvider color_provider;
  color_provider.GenerateColorMapForTesting();
  float scale = GetScaleFactor();
  const SkBitmap expected_bitmap =
      icon.Rasterize(&color_provider).GetRepresentation(scale).GetBitmap();

  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_).WithIcon(std::move(icon)).Build();

  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());

  SkBitmap actual_bitmap = fake_dialog_manager_->GetTitleIcon();

  EXPECT_TRUE(gfx::test::AreBitmapsEqual(expected_bitmap, actual_bitmap));
  EXPECT_FALSE(dialog_destroyed_);
}

TEST_F(ModalDialogWrapperTest, ShowsMenuItems) {
  // --- Item 1: SkBitmap-based ---
  auto icon1 = CreateBitmapImage(SK_ColorRED);
  ui::ColorProvider color_provider;
  color_provider.GenerateColorMapForTesting();
  float scale = GetScaleFactor();
  const SkBitmap expected_bitmap1 =
      icon1.Rasterize(&color_provider).GetRepresentation(scale).GetBitmap();
  const std::u16string label1 = u"Red Bitmap Item";

  // --- Item 2: VectorIcon-based ---
  auto icon2 =
      ui::ImageModel::FromVectorIcon(kTestIcon, SK_ColorBLUE, kIconDim);
  const SkBitmap expected_bitmap2 =
      icon2.Rasterize(&color_provider).GetRepresentation(scale).GetBitmap();
  const std::u16string label2 = u"Blue Vector Item";

  // --- Build and Show ---
  auto dialog_model = DialogModelBuilder(&dialog_destroyed_)
                          .AddMenuItem(std::move(icon1), label1)
                          .AddMenuItem(std::move(icon2), label2)
                          .Build();
  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());

  // --- Assert ---
  std::vector<std::u16string> actual_labels =
      fake_dialog_manager_->GetMenuItemTexts();
  std::vector<SkBitmap> actual_icons = fake_dialog_manager_->GetMenuItemIcons();
  // Try a null callback
  fake_dialog_manager_->ClickMenuItem(0);

  ASSERT_EQ(actual_labels.size(), 2u);
  ASSERT_EQ(actual_icons.size(), 2u);

  EXPECT_EQ(actual_labels[0], label1);
  EXPECT_EQ(actual_labels[1], label2);
  EXPECT_TRUE(gfx::test::AreBitmapsEqual(actual_icons[0], expected_bitmap1));
  EXPECT_TRUE(gfx::test::AreBitmapsEqual(actual_icons[1], expected_bitmap2));

  EXPECT_FALSE(dialog_destroyed_);
}

TEST_F(ModalDialogWrapperTest, MenuItem_Callbacks) {
  bool callback1_called = false;
  bool callback2_called = false;
  auto icon = CreateBitmapImage(SK_ColorRED);

  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_)
          .AddMenuItemWithCallback(
              icon, u"Item 1",
              base::BindLambdaForTesting([&]() { callback1_called = true; }))
          .AddMenuItemWithCallback(
              icon, u"Item 2",
              base::BindLambdaForTesting([&]() { callback2_called = true; }))
          .Build();
  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());

  fake_dialog_manager_->ClickMenuItem(1);

  EXPECT_FALSE(callback1_called);
  EXPECT_TRUE(callback2_called);

  fake_dialog_manager_->ClickMenuItem(0);
  EXPECT_TRUE(callback1_called);
}

TEST_F(ModalDialogWrapperTest, MenuItem_CallbackDismissesDialog) {
  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_)
          .AddMenuItemWithCallback(
              CreateBitmapImage(SK_ColorRED), u"Item",
              base::BindLambdaForTesting([&]() {
                ModalDialogWrapper::GetDialogForTesting()->Close();
              }))
          .Build();
  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());

  fake_dialog_manager_->ClickMenuItem(0);

  EXPECT_TRUE(dialog_destroyed_);
}

TEST_F(ModalDialogWrapperTest, DismissalCause_ExternalDismissal) {
  std::optional<ui::ModalDialogWrapper::DismissalCause> observed_cause;

  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_)
          .WithCloseAction(base::BindLambdaForTesting([&]() {
            // Check the cause right before the dialog is destroyed.
            observed_cause =
                ModalDialogWrapper::GetDialogForTesting()->GetDismissalCause();
          }))
          .Build();

  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());

  // Simulate Java dismissing the dialog because the tab was destroyed.
  fake_dialog_manager_->DismissAllDialogs(
      static_cast<int>(ui::ModalDialogWrapper::DismissalCause::TAB_DESTROYED));

  EXPECT_TRUE(dialog_destroyed_);
  EXPECT_EQ(observed_cause,
            ui::ModalDialogWrapper::DismissalCause::TAB_DESTROYED);
}

TEST_F(ModalDialogWrapperTest, DismissalCause_NativeClose) {
  std::optional<ui::ModalDialogWrapper::DismissalCause> observed_cause;

  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_)
          .WithCloseAction(base::BindLambdaForTesting([&]() {
            observed_cause =
                ModalDialogWrapper::GetDialogForTesting()->GetDismissalCause();
          }))
          .Build();

  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());

  // Close the dialog explicitly from native code.
  ModalDialogWrapper::GetDialogForTesting()->Close();

  EXPECT_TRUE(dialog_destroyed_);
  EXPECT_EQ(observed_cause,
            ui::ModalDialogWrapper::DismissalCause::DISMISSED_BY_NATIVE);
}

TEST_F(ModalDialogWrapperTest, DismissalCause_NotSetOnPositiveButtonClick) {
  std::optional<ui::ModalDialogWrapper::DismissalCause> observed_cause;

  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_)
          .WithOkButton(base::BindLambdaForTesting([&]() {
            // The Java side routes POSITIVE_BUTTON_CLICKED to
            // PositiveButtonClicked(), which doesn't populate the
            // dismissal_cause_.
            observed_cause =
                ModalDialogWrapper::GetDialogForTesting()->GetDismissalCause();
          }))
          .Build();

  ModalDialogWrapper::ShowTabModal(std::move(dialog_model), window_->get());

  fake_dialog_manager_->ClickPositiveButton();

  EXPECT_TRUE(dialog_destroyed_);
  EXPECT_EQ(observed_cause, std::nullopt);
}

TEST_F(ModalDialogWrapperTest, BubbleAnchor_FromSlotAndWindowRectDp) {
  BubbleAnchor slot_anchor =
      BubbleAnchor::FromSlot(BubbleAnchorSlot::kLocationBarStatusIcon);
  EXPECT_EQ(slot_anchor.slot(), BubbleAnchorSlot::kLocationBarStatusIcon);
  EXPECT_EQ(slot_anchor.window_rect_dp(), std::nullopt);

  gfx::Rect rect_dp(12, 24, 80, 40);
  BubbleAnchor rect_anchor = BubbleAnchor::FromWindowRectDp(rect_dp);
  EXPECT_EQ(rect_anchor.slot(), BubbleAnchorSlot::kTopCenter);
  EXPECT_EQ(rect_anchor.window_rect_dp(), rect_dp);

  BubbleAnchor copied = rect_anchor;
  EXPECT_EQ(copied.window_rect_dp(), rect_dp);
  BubbleAnchor moved = std::move(copied);
  EXPECT_EQ(moved.window_rect_dp(), rect_dp);
}

TEST_F(ModalDialogWrapperTest, ShowBubble_NullWindowIsNoOp) {
  auto dialog_model = DialogModelBuilder(&dialog_destroyed_).Build();

  ModalDialogWrapper::ShowBubble(
      std::move(dialog_model), /*window=*/nullptr,
      BubbleAnchor::FromSlot(BubbleAnchorSlot::kTopCenter));

  EXPECT_FALSE(dialog_destroyed_);
}

TEST_F(ModalDialogWrapperTest,
       ShowBubble_FallsBackToTabModalWhenNoBubbleManager) {
  bool ok_called = false;
  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_)
          .WithOkButton(base::BindLambdaForTesting([&]() { ok_called = true; }))
          .Build();

  ModalDialogWrapper::ShowBubble(
      std::move(dialog_model), window_->get(),
      BubbleAnchor::FromSlot(BubbleAnchorSlot::kShareButton));

  fake_dialog_manager_->ClickPositiveButton();
  EXPECT_TRUE(ok_called);
  EXPECT_TRUE(dialog_destroyed_);
}

TEST_F(ModalDialogWrapperTest, ShowBubble_SlotAnchorAndDefaults) {
  bool ok_called = false;
  ScopedFakeBubbleManager fake_bubble_manager(window_->get());
  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_)
          .WithOkButton(base::BindLambdaForTesting([&]() { ok_called = true; }))
          .Build();

  ModalDialogWrapper::ShowBubble(
      std::move(dialog_model), window_->get(),
      BubbleAnchor::FromSlot(BubbleAnchorSlot::kShareButton));

  EXPECT_TRUE(fake_bubble_manager.IsShowing());
  EXPECT_EQ(fake_bubble_manager.GetShowCount(), 1);
  EXPECT_EQ(fake_bubble_manager.GetAnchorSlot(),
            BubbleAnchorSlot::kShareButton);
  EXPECT_FALSE(fake_bubble_manager.HasAnchorWindowRectDp());
  EXPECT_TRUE(fake_bubble_manager.GetCancelOnTouchOutside());
  EXPECT_TRUE(fake_bubble_manager.ShouldDismissOnNarrowResize());
  EXPECT_TRUE(fake_bubble_manager.IsTabScoped());
  EXPECT_FALSE(dialog_destroyed_);

  fake_bubble_manager.ClickPositiveButton();
  EXPECT_TRUE(ok_called);
  EXPECT_TRUE(dialog_destroyed_);
  EXPECT_FALSE(fake_bubble_manager.IsShowing());
  EXPECT_EQ(ModalDialogWrapper::GetDialogForTesting(), nullptr);
}

TEST_F(ModalDialogWrapperTest, ShowBubble_WindowRectAnchorAndCustomOptions) {
  bool cancel_called = false;
  ScopedFakeBubbleManager fake_bubble_manager(window_->get());
  auto dialog_model = DialogModelBuilder(&dialog_destroyed_)
                          .WithCancelButton(base::BindLambdaForTesting(
                              [&]() { cancel_called = true; }))
                          .DisableCloseOnDeactivate()
                          .Build();

  gfx::Rect expected_rect(10, 20, 100, 50);
  ModalDialogWrapper::ShowBubble(std::move(dialog_model), window_->get(),
                                 BubbleAnchor::FromWindowRectDp(expected_rect),
                                 /*dismiss_on_narrow_resize=*/false,
                                 /*tab_scoped=*/false);

  EXPECT_TRUE(fake_bubble_manager.IsShowing());
  EXPECT_TRUE(fake_bubble_manager.HasAnchorWindowRectDp());
  EXPECT_EQ(fake_bubble_manager.GetAnchorWindowRectDp(), expected_rect);
  EXPECT_FALSE(fake_bubble_manager.GetCancelOnTouchOutside());
  EXPECT_FALSE(fake_bubble_manager.ShouldDismissOnNarrowResize());
  EXPECT_FALSE(fake_bubble_manager.IsTabScoped());

  fake_bubble_manager.ClickNegativeButton();
  EXPECT_TRUE(cancel_called);
  EXPECT_TRUE(dialog_destroyed_);
  EXPECT_FALSE(fake_bubble_manager.IsShowing());
}

TEST_F(ModalDialogWrapperTest, ShowBubble_ExternalDismissalRecordsCause) {
  bool closed = false;
  std::optional<ModalDialogWrapper::DismissalCause> observed_cause;
  ScopedFakeBubbleManager fake_bubble_manager(window_->get());
  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_)
          .WithCloseAction(base::BindLambdaForTesting([&]() {
            closed = true;
            observed_cause =
                ModalDialogWrapper::GetDialogForTesting()->GetDismissalCause();
          }))
          .Build();

  ModalDialogWrapper::ShowBubble(
      std::move(dialog_model), window_->get(),
      BubbleAnchor::FromSlot(BubbleAnchorSlot::kMenuButton));

  fake_bubble_manager.Dismiss(
      ModalDialogWrapper::DismissalCause::TOUCH_OUTSIDE);

  EXPECT_TRUE(closed);
  EXPECT_TRUE(dialog_destroyed_);
  EXPECT_EQ(observed_cause, ModalDialogWrapper::DismissalCause::TOUCH_OUTSIDE);
}

TEST_F(ModalDialogWrapperTest, ShowBubble_CloseFromNativeDismissesBubble) {
  bool closed = false;
  std::optional<ModalDialogWrapper::DismissalCause> observed_cause;
  ScopedFakeBubbleManager fake_bubble_manager(window_->get());
  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_)
          .WithCloseAction(base::BindLambdaForTesting([&]() {
            closed = true;
            observed_cause =
                ModalDialogWrapper::GetDialogForTesting()->GetDismissalCause();
          }))
          .Build();

  ModalDialogWrapper::ShowBubble(
      std::move(dialog_model), window_->get(),
      BubbleAnchor::FromSlot(BubbleAnchorSlot::kBookmarkButton));

  ModalDialogWrapper::GetDialogForTesting()->Close();

  EXPECT_TRUE(closed);
  EXPECT_TRUE(dialog_destroyed_);
  EXPECT_FALSE(fake_bubble_manager.IsShowing());
  EXPECT_EQ(fake_bubble_manager.GetLastDismissalCause(),
            ModalDialogWrapper::DismissalCause::DISMISSED_BY_NATIVE);
  EXPECT_EQ(observed_cause,
            ModalDialogWrapper::DismissalCause::DISMISSED_BY_NATIVE);
}

TEST_F(ModalDialogWrapperTest,
       ShowBubble_SynchronousDismissDuringShowDoesNotUaf) {
  bool closed = false;
  ScopedFakeBubbleManager fake_bubble_manager(window_->get());
  fake_bubble_manager.SetDismissSynchronouslyOnShow(true);
  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_)
          .WithCloseAction(base::BindLambdaForTesting([&]() { closed = true; }))
          .Build();

  ModalDialogWrapper::ShowBubble(
      std::move(dialog_model), window_->get(),
      BubbleAnchor::FromSlot(BubbleAnchorSlot::kTopCenter));

  EXPECT_TRUE(closed);
  EXPECT_TRUE(dialog_destroyed_);
  EXPECT_FALSE(fake_bubble_manager.IsShowing());
  EXPECT_EQ(ModalDialogWrapper::GetDialogForTesting(), nullptr);
}

TEST_F(ModalDialogWrapperTest, ShowBubble_WorksWithoutModalDialogManager) {
  fake_dialog_manager_.reset();
  bool ok_called = false;
  ScopedFakeBubbleManager fake_bubble_manager(window_->get());
  auto dialog_model =
      DialogModelBuilder(&dialog_destroyed_)
          .WithOkButton(base::BindLambdaForTesting([&]() { ok_called = true; }))
          .Build();

  ModalDialogWrapper::ShowBubble(
      std::move(dialog_model), window_->get(),
      BubbleAnchor::FromSlot(BubbleAnchorSlot::kShareButton));

  EXPECT_TRUE(fake_bubble_manager.IsShowing());
  fake_bubble_manager.ClickPositiveButton();
  EXPECT_TRUE(ok_called);
  EXPECT_TRUE(dialog_destroyed_);
}

TEST_F(ModalDialogWrapperTest, ShowBubble_MultipleConcurrentBubbles) {
  bool destroyed_1 = false;
  bool destroyed_2 = false;
  bool ok_2_called = false;
  {
    ScopedFakeBubbleManager fake_bubble_manager(window_->get());
    ModalDialogWrapper::ShowBubble(
        DialogModelBuilder(&destroyed_1).Build(), window_->get(),
        BubbleAnchor::FromSlot(BubbleAnchorSlot::kShareButton));
    ModalDialogWrapper::ShowBubble(
        DialogModelBuilder(&destroyed_2)
            .WithOkButton(
                base::BindLambdaForTesting([&]() { ok_2_called = true; }))
            .Build(),
        window_->get(), BubbleAnchor::FromSlot(BubbleAnchorSlot::kMenuButton));

    EXPECT_EQ(fake_bubble_manager.GetActiveBubbleCount(), 2);
    // Positive button click dismisses the topmost (second) bubble.
    fake_bubble_manager.ClickPositiveButton();
    EXPECT_TRUE(ok_2_called);
    EXPECT_TRUE(destroyed_2);
    EXPECT_FALSE(destroyed_1);
    EXPECT_EQ(fake_bubble_manager.GetActiveBubbleCount(), 1);
  }
  // ScopedFakeBubbleManager destruction dismisses the remaining bubble.
  EXPECT_TRUE(destroyed_1);
  EXPECT_EQ(ModalDialogWrapper::GetDialogForTesting(), nullptr);
}

}  // namespace ui
