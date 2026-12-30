// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/examples_window.h"

#include <algorithm>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/i18n/base_i18n_switches.h"
#include "base/i18n/rtl.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/path_service.h"
#include "base/process/launch.h"
#include "base/stl_util.h"
#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/strings/utf_string_conversions.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/base/ui_base_paths.h"
#include "ui/color/color_id.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/background.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/controls/button/checkbox.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/tabbed_pane/tabbed_pane.h"
#include "ui/views/controls/tabbed_pane/tabbed_pane_listener.h"
#include "ui/views/examples/create_examples.h"
#include "ui/views/examples/example_descriptor.h"
#include "ui/views/examples/examples_window_internal.h"
#include "ui/views/examples/grit/views_examples_resources.h"
#include "ui/views/examples/theme_tracking_checkbox.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/window/dialog_delegate.h"

namespace views::examples {

namespace {

constexpr char kEnableExamples[] = "enable-examples";

// An example descriptor together with the resolved name of the example.
struct NamedExample {
  std::string name;
  ExampleDescriptor descriptor;
};

using NamedExampleVector = std::vector<NamedExample>;

NamedExampleVector GetExamplesToShow(ExampleDescriptorVector descriptors) {
  using StringViewVector = std::vector<std::string_view>;
  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();

  // Resolve the names once; this requires the ResourceBundle.
  NamedExampleVector examples;
  examples.reserve(descriptors.size());
  for (ExampleDescriptor& descriptor : descriptors) {
    std::string name = descriptor.title.Get();
    examples.push_back({std::move(name), std::move(descriptor)});
  }

  std::ranges::sort(examples, {}, &NamedExample::name);

  std::string enable_examples =
      command_line->GetSwitchValueASCII(kEnableExamples);

  if (!enable_examples.empty()) {
    // Filter examples to show based on the command line switch.
    StringViewVector enabled =
        base::SplitStringPiece(enable_examples, ";,", base::TRIM_WHITESPACE,
                               base::SPLIT_WANT_NONEMPTY);

    // Transform list of examples to just the list of names.
    StringViewVector example_names;
    std::ranges::transform(examples, std::back_inserter(example_names),
                           &NamedExample::name);

    std::ranges::sort(enabled);

    // Get an intersection of list of titles between the full list and the list
    // from the command-line.
    StringViewVector valid_examples =
        base::STLSetIntersection<StringViewVector>(enabled, example_names);

    // If there are still example names in the list, only include the examples
    // from the list.
    if (!valid_examples.empty()) {
      std::erase_if(examples, [&](const NamedExample& example) {
        return !std::ranges::contains(valid_examples, example.name);
      });
    }
  } else if (command_line->HasSwitch(kEnableExamples)) {
    std::string titles;
    for (const NamedExample& example : examples) {
      titles = base::StrCat({titles, "\n\t", example.name});
    }
    std::cout << "By default, all examples will be shown.\n";
    std::cout << "You may want to specify the example(s) you want to run:"
              << titles << '\n';
  }
  return examples;
}

}  // namespace

bool CheckCommandLineUsage() {
  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();
  if (command_line->HasSwitch("help")) {
    // Print the program usage.
    std::cout << "Usage: " << command_line->GetProgram() << " [--"
              << kEnableExamples << "=<example1,[example2...]>]\n";
    return true;
  }
  return false;
}

class ExamplesWindowContentsView : public View, public TabbedPaneListener {
  METADATA_HEADER(ExamplesWindowContentsView, View)

 public:
  explicit ExamplesWindowContentsView(NamedExampleVector examples) {
    SetBackground(CreateSolidBackground(ui::kColorDialogBackground));
    LayoutProvider* layout_provider = views::LayoutProvider::Get();

    auto* layout = SetLayoutManager(
        std::make_unique<views::BoxLayout>(BoxLayout::Orientation::kVertical));

    auto* header = AddChildView(std::make_unique<BoxLayoutView>());
    header->SetOrientation(BoxLayout::Orientation::kHorizontal);
    header->SetBetweenChildSpacing(layout_provider->GetDistanceMetric(
        DISTANCE_RELATED_CONTROL_HORIZONTAL));
    header->SetInsideBorderInsets(
        layout_provider->GetInsetsMetric(INSETS_DIALOG_SUBSECTION));

    header->AddChildView(std::make_unique<ThemeTrackingCheckbox>(
        l10n_util::GetStringUTF16(IDS_EXAMPLES_DARK_MODE_CHECKBOX)));

    rtl_checkbox_ = header->AddChildView(std::make_unique<Checkbox>(
        l10n_util::GetStringUTF16(IDS_EXAMPLES_RTL_CHECKBOX),
        base::BindRepeating(&ExamplesWindowContentsView::OnRTLToggled,
                            base::Unretained(this))));

    rtl_checkbox_->SetChecked(base::i18n::IsRTL());

    auto tabbed_pane =
        std::make_unique<TabbedPane>(TabbedPane::Orientation::kVertical,
                                     TabbedPane::TabStripStyle::kBorder, true);

    tabbed_pane_ = AddChildView(std::move(tabbed_pane));
    layout->SetFlexForView(tabbed_pane_, 1);
    CreateSidePanel(std::move(examples));

    // The status area keeps its height when it's empty, so that showing a
    // status doesn't lay out the examples again.
    status_label_ = AddChildView(std::make_unique<Label>());
    tabbed_pane_->SetListener(this);

    // TabbedPane selects the first tab when it's added, before the listener is
    // set, so TabSelectedAt() isn't called for it. Realize it explicitly. If
    // there are no examples, the index is TabbedPaneTabStrip::kNoSelectedTab,
    // which RealizeExample() ignores.
    selected_index_ = tabbed_pane_->GetSelectedTabIndex();
    RealizeExample(selected_index_);
  }

  // Sets the status area (at the bottom of the window) to |status|.
  void SetStatus(std::string_view status) {
    status_label_->SetText(base::UTF8ToUTF16(status));
  }

  void TabSelectedAt(int index) override {
    DestroyExample(selected_index_);
    status_label_->SetText(u"");
    selected_index_ = base::checked_cast<size_t>(index);
    RealizeExample(selected_index_);
  }

 private:
  // State of a single example (one tab).
  struct ExampleSlot {
    explicit ExampleSlot(NamedExample example) : example(std::move(example)) {}
    ExampleSlot(ExampleSlot&&) noexcept = default;
    ExampleSlot& operator=(ExampleSlot&&) noexcept = default;
    ~ExampleSlot() = default;

    // The example's descriptor and its resolved name, used as the tab title.
    NamedExample example;

    // Contents of the tab; owned by the TabbedPane. Holds the container of
    // the example while the example is realized, and nothing otherwise.
    raw_ptr<View> host = nullptr;

    // Null until the example is realized.
    std::unique_ptr<ExampleBase> instance;
  };

  // View:
  gfx::Size CalculatePreferredSize(
      const SizeBounds& /*available_size*/) const override {
    // The initial window size is computed in ShowExamplesWindow() from the
    // display size; the preferred size is only used as a fallback when no
    // display is available.
    return internal::kMinimumInitialSize;
  }
  gfx::Size GetMinimumSize() const override { return gfx::Size(50, 50); }

  // Adds an empty tab for every example. The examples themselves are created
  // lazily, when their tab is selected (see RealizeExample()).
  void CreateSidePanel(NamedExampleVector examples) {
    slots_.reserve(examples.size());
    for (NamedExample& example : examples) {
      ExampleSlot& slot = slots_.emplace_back(std::move(example));
      auto host = std::make_unique<View>();
      host->SetUseDefaultFillLayout(true);
      slot.host = tabbed_pane_->AddTab(base::UTF8ToUTF16(slot.example.name),
                                       std::move(host));
    }
  }

  // Creates the example at `index` and its views, if not done already.
  void RealizeExample(size_t index) {
    if (index >= slots_.size()) {
      return;
    }
    ExampleSlot& slot = slots_[index];
    if (slot.instance) {
      return;
    }
    slot.instance = slot.example.descriptor.create_fn.Run();
    // Set the container first, so that it's available to the example while
    // its views are created and attached. Build the example's view tree before
    // attaching it to the host, so that the views are added to the widget in
    // one step. Some examples (e.g. NotificationExample) observe the container
    // and rely on OnViewAddedToWidget() being called when it is attached.
    auto container = std::make_unique<View>();
    // The container fills its child, so an example's root view (e.g. from
    // CreateExampleLayout()) takes up the whole tab. Examples that set their
    // own layout manager on the container replace this.
    container->SetUseDefaultFillLayout(true);
    slot.instance->SetContainer(container.get());
    slot.instance->CreateExampleView(container.get());
    slot.host->AddChildView(std::move(container));
  }

  // Destroys the example at `index` and its views, if it exists. The example is
  // created again by the next RealizeExample() call.
  void DestroyExample(size_t index) {
    if (index >= slots_.size()) {
      return;
    }
    ExampleSlot& slot = slots_[index];
    if (!slot.instance) {
      return;
    }
    // Close the widgets owned by the examples window (e.g. the example's
    // dialogs and bubbles). They all belong to this example, since only
    // the selected example exists.
    if (Widget* widget = GetWidget()) {
      Widget::ForEachOwnedWidget(
          widget->GetNativeView(),
          [](Widget* owned_widget) { owned_widget->CloseNow(); });
    }
    slot.instance.reset();
    slot.host->RemoveAllChildViews();
  }

  void OnRTLToggled() {
    Widget* widget = GetWidget();
    if (!widget) {
      return;
    }

    const bool enable_rtl = rtl_checkbox_->GetChecked();
    auto dialog_model =
        ui::DialogModel::Builder()
            .SetTitle(l10n_util::GetStringUTF16(
                IDS_EXAMPLES_RTL_RESTART_DIALOG_TITLE))
            .AddParagraph(ui::DialogModelLabel(l10n_util::GetStringUTF16(
                IDS_EXAMPLES_RTL_RESTART_DIALOG_BODY)))
            .AddOkButton(
                base::BindOnce(&ExamplesWindowContentsView::RestartExamples,
                               weak_ptr_factory_.GetWeakPtr(), enable_rtl),
                ui::DialogModel::Button::Params().SetLabel(
                    l10n_util::GetStringUTF16(
                        IDS_EXAMPLES_RTL_RESTART_DIALOG_OK_BUTTON)))
            .AddCancelButton(
                base::BindOnce(&ExamplesWindowContentsView::RevertRTLCheckbox,
                               weak_ptr_factory_.GetWeakPtr()))
            .SetCloseActionCallback(
                base::BindOnce(&ExamplesWindowContentsView::RevertRTLCheckbox,
                               weak_ptr_factory_.GetWeakPtr()))
            .Build();

    auto dialog_host = BubbleDialogModelHost::CreateModal(
        std::move(dialog_model), ui::mojom::ModalType::kWindow,
        /*autosize=*/false);
    Widget* dialog_widget = DialogDelegate::CreateDialogWidget(
        std::move(dialog_host), widget->GetNativeWindow(),
        widget->GetNativeView());

    // CenterWindow call is needed to prevent the dialog from positioning into
    // the corner of the screen
    dialog_widget->CenterWindow(
        dialog_widget->non_client_view()->GetPreferredSize({}));
    dialog_widget->Show();
  }

  void RestartExamples(bool enable_rtl) {
    base::FilePath exe_path;
    base::PathService::Get(base::FILE_EXE, &exe_path);
    base::CommandLine command_line = internal::BuildRestartCommandLine(
        *base::CommandLine::ForCurrentProcess(), exe_path, enable_rtl);
    if (base::LaunchProcess(command_line, base::LaunchOptions()).IsValid()) {
      if (Widget* widget = GetWidget()) {
        widget->Close();
      }
    } else {
      RevertRTLCheckbox();
    }
  }

  void RevertRTLCheckbox() { rtl_checkbox_->SetChecked(base::i18n::IsRTL()); }

  raw_ptr<Label> status_label_ = nullptr;
  raw_ptr<TabbedPane> tabbed_pane_ = nullptr;
  std::vector<ExampleSlot> slots_;

  // Index of the selected example, the only one that is realized.
  size_t selected_index_ = TabbedPaneTabStrip::kNoSelectedTab;
  raw_ptr<Checkbox> rtl_checkbox_ = nullptr;
  base::WeakPtrFactory<ExamplesWindowContentsView> weak_ptr_factory_{this};
};

class ExamplesWindowContents : public WidgetDelegate {
 public:
  ExamplesWindowContents(base::OnceClosure on_close,
                         NamedExampleVector examples)
      : on_close_(std::move(on_close)) {
    SetHasWindowSizeControls(true);
    SetContentsView(
        std::make_unique<ExamplesWindowContentsView>(std::move(examples)));
    instance_ = this;
  }

  ExamplesWindowContents(const ExamplesWindowContents&) = delete;
  ExamplesWindowContents& operator=(const ExamplesWindowContents&) = delete;

  ~ExamplesWindowContents() override = default;

  static ExamplesWindowContents* instance() { return instance_; }

 private:
  // WidgetDelegate:
  std::u16string GetWindowTitle() const override { return u"Views Examples"; }
  void WindowClosing() override {
    instance_ = nullptr;
    if (on_close_) {
      std::move(on_close_).Run();
    }
  }

  static ExamplesWindowContents* instance_;
  base::OnceClosure on_close_;
};

// static
ExamplesWindowContents* ExamplesWindowContents::instance_ = nullptr;

Widget* GetExamplesWidget() {
  return ExamplesWindowContents::instance()
             ? ExamplesWindowContents::instance()->GetWidget()
             : nullptr;
}

namespace internal {

gfx::Size GetInitialWindowSize(const gfx::Rect& work_area) {
  gfx::Size size;
  // Maintain a 4:3 width:height ratio. Calculate initial height as 60% of
  // work area for landscape screen orientation or width as 60% of work
  // area for portrait.
  if (work_area.width() > work_area.height()) {
    size.set_height(work_area.height() * 6 / 10);
    size.set_width(size.height() * 4 / 3);
  } else {
    size.set_width(work_area.width() * 6 / 10);
    size.set_height(size.width() * 3 / 4);
  }
  size.SetToMax(kMinimumInitialSize);
  return size;
}

base::CommandLine BuildRestartCommandLine(
    const base::CommandLine& current_command_line,
    const base::FilePath& executable_path,
    bool enable_rtl) {
  base::CommandLine command_line(current_command_line);
  if (!executable_path.empty()) {
    command_line.SetProgram(executable_path);
  }
  command_line.RemoveSwitch(switches::kForceUIDirection);
  command_line.AppendSwitchASCII(
      switches::kForceUIDirection,
      enable_rtl ? switches::kForceDirectionRTL : switches::kForceDirectionLTR);
  return command_line;
}

}  // namespace internal

void ShowExamplesWindow(base::OnceClosure on_close,
                        ExampleDescriptorVector examples,
                        gfx::NativeWindow window_context,
                        bool under_test) {
  if (ExamplesWindowContents::instance()) {
    ExamplesWindowContents::instance()->GetWidget()->Activate();
  } else {
    Widget* widget = new Widget;
    Widget::InitParams params(Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET,
                              Widget::InitParams::TYPE_WINDOW);
    params.delegate = new ExamplesWindowContents(
        std::move(on_close), GetExamplesToShow(std::move(examples)));
    params.context = window_context;
    params.name = kExamplesWidgetName;
    // display::Screen::Get() can be null in minimal environments. In that case
    // `params.bounds` stays empty and the widget is centered at the preferred
    // size of its contents (see Widget::SetInitialBounds()).
    if (display::Screen* screen = display::Screen::Get()) {
      const display::Display display =
          window_context ? screen->GetDisplayNearestWindow(window_context)
                         : screen->GetPrimaryDisplay();
      gfx::Rect bounds = display.work_area();
      bounds.ClampToCenteredSize(under_test
                                     ? internal::kMinimumInitialSize
                                     : internal::GetInitialWindowSize(bounds));
      params.bounds = bounds;
    }
    widget->Init(std::move(params));
    widget->Show();
  }
}

void PrintStatus(std::string_view status) {
  if (!ExamplesWindowContents::instance()) {
    return;
  }
  auto* view = AsViewClass<ExamplesWindowContentsView>(
      ExamplesWindowContents::instance()->GetContentsView());
  if (!view) {
    return;
  }
  view->SetStatus(status);
}

BEGIN_METADATA(ExamplesWindowContentsView)
END_METADATA

}  // namespace views::examples
