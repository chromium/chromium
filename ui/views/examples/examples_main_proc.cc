// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/examples_main_proc.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/base_switches.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/i18n/icu_util.h"
#include "base/lazy_instance.h"
#include "base/memory/ptr_util.h"
#include "base/path_service.h"
#include "base/power_monitor/power_monitor.h"
#include "base/power_monitor/power_monitor_device_source.h"
#include "base/run_loop.h"
#include "base/test/allow_check_is_test_for_testing.h"
#include "base/test/scoped_run_loop_timeout.h"
#include "base/test/task_environment.h"
#include "base/test/test_discardable_memory_allocator.h"
#include "base/test/test_timeouts.h"
#include "build/build_config.h"
#include "components/viz/host/host_frame_sink_manager.h"
#include "components/viz/service/frame_sinks/frame_sink_manager_impl.h"
#include "mojo/core/embedder/embedder.h"
#include "ui/accessibility/platform/ax_platform_for_test.h"
#include "ui/base/buildflags.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/ime/init/input_method_initializer.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/base/ui_base_paths.h"
#include "ui/color/color_provider_manager.h"
#include "ui/compositor/compositor_switches.h"
#include "ui/compositor/test/in_process_context_factory.h"
#include "ui/compositor/test/test_context_factories.h"
#include "ui/display/screen.h"
#include "ui/gfx/font_util.h"
#include "ui/gfx/image/image.h"
#include "ui/gl/gl_implementation.h"
#include "ui/gl/gl_utils.h"
#include "ui/gl/init/gl_factory.h"
#include "ui/views/buildflags.h"
#include "ui/views/examples/example_base.h"
#include "ui/views/examples/examples_color_mixer.h"
#include "ui/views/examples/examples_window.h"
#include "ui/views/test/desktop_test_views_delegate.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"

#if defined(USE_AURA)
#include "ui/aura/env.h"
#include "ui/wm/core/wm_state.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "ui/views/examples/examples_views_delegate_chromeos.h"
#endif

#if BUILDFLAG(ENABLE_DESKTOP_AURA)
#include "ui/views/widget/desktop_aura/desktop_screen.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "ui/base/win/scoped_ole_initializer.h"
#endif

#if BUILDFLAG(ENABLE_PIXEL_DIFF_TEST_SUPPORT)
#include "ui/views/examples/examples_skia_gold_pixel_diff.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "ui/views/examples/examples_main_proc_mac_parts.h"
#endif

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

namespace views::examples {

namespace {

#if BUILDFLAG(ENABLE_PIXEL_DIFF_TEST_SUPPORT)
bool ShouldRunPixelDiff() {
#if BUILDFLAG(IS_WIN)
  return true;
#else
  return base::CommandLine::ForCurrentProcess()->HasSwitch("verify-pixels");
#endif
}
#endif

}  // namespace

base::LazyInstance<base::TestDiscardableMemoryAllocator>::DestructorAtExit
    g_discardable_memory_allocator = LAZY_INSTANCE_INITIALIZER;

bool g_initialized_once = false;

ExamplesExitCode ExamplesMainProc(bool under_test,
                                  ExampleDescriptorVector examples) {
  base::test::AllowCheckIsTestForTesting();

#if BUILDFLAG(IS_WIN)
  ui::ScopedOleInitializer ole_initializer;
#endif

#if BUILDFLAG(IS_MAC)
  ExamplesMainProcMacParts();
#endif

  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();

  if (CheckCommandLineUsage()) {
    return ExamplesExitCode::kSucceeded;
  }

  std::unique_ptr<ui::AXPlatformForTest> ax_platform;
  if (!under_test) {
    ax_platform = std::make_unique<ui::AXPlatformForTest>();
  }

  base::FeatureList::InitInstance(
      command_line->GetSwitchValueASCII(switches::kEnableFeatures),
      command_line->GetSwitchValueASCII(switches::kDisableFeatures));

  if (under_test) {
    command_line->AppendSwitch(switches::kEnablePixelOutputInTests);
  }

#if BUILDFLAG(IS_OZONE)
  ui::OzonePlatform::InitParams params;
  params.single_process = true;
  ui::OzonePlatform::InitializeForGPU(params);
#endif

  // ExamplesMainProc can be called multiple times in a test suite.
  // These methods should only be initialized once.
  if (!g_initialized_once) {
    mojo::core::Init();
    base::i18n::InitializeICU();
    gfx::InitializeFonts();

    // Under test, ExamplesTestSuite initializes GL, paths, resources, and
    // examples color mixers once per process.
    if (!under_test) {
      gl::init::InitializeGLOneOff(
          /*gpu_preference=*/gl::GpuPreference::kDefault);
      ui::RegisterPathProvider();

      base::DiscardableMemoryAllocator::SetInstance(
          g_discardable_memory_allocator.Pointer());

      base::FilePath ui_test_pak_path;
      CHECK(base::PathService::Get(ui::UI_TEST_PAK, &ui_test_pak_path));
      ui::ResourceBundle::InitSharedInstanceWithPakPath(ui_test_pak_path);

      base::FilePath views_examples_resources_pak_path;
      CHECK(base::PathService::Get(base::DIR_ASSETS,
                                   &views_examples_resources_pak_path));
      ui::ResourceBundle::GetSharedInstance().AddDataPackFromPath(
          views_examples_resources_pak_path.AppendASCII(
              "views_examples_resources.pak"),
          ui::k100Percent);

      ui::ColorProviderManager::Get().AppendColorProviderInitializer(
          base::BindRepeating(&AddExamplesColorMixers));
    }

    g_initialized_once = true;
  }

  // Viz depends on the task environment to correctly tear down.
  base::test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::UI);

  // The ContextFactory must exist before any Compositors are created.
  auto context_factories =
      std::make_unique<ui::TestContextFactories>(under_test,
                                                 /*output_to_window=*/true);

#if BUILDFLAG(IS_WIN)
  context_factories->GetContextFactory()->set_initialize_direct_composition(
      true);
#endif

#if defined(USE_AURA)
  std::unique_ptr<aura::Env> env;
  if (!under_test) {
    env = aura::Env::CreateInstance();
  }
  aura::Env::GetInstance()->set_context_factory(
      context_factories->GetContextFactory());
#endif
  ui::InitializeInputMethodForTesting();

  ExamplesExitCode compare_result = ExamplesExitCode::kSucceeded;

  {
#if BUILDFLAG(IS_CHROMEOS)
    ExamplesViewsDelegateChromeOS views_delegate;
#else  // BUILDFLAG(IS_CHROMEOS)
    views::DesktopTestViewsDelegate views_delegate;
    views_delegate.set_use_desktop_native_widgets(true);
#if BUILDFLAG(IS_MAC)
    views_delegate.set_context_factory(context_factories->GetContextFactory());
#endif
#if defined(USE_AURA)
    wm::WMState wm_state;
#endif
#endif  // !BUILDFLAG(IS_CHROMEOS)
#if BUILDFLAG(IS_MAC)
    display::ScopedNativeScreen desktop_screen;
#elif BUILDFLAG(ENABLE_DESKTOP_AURA)
    std::unique_ptr<display::Screen> desktop_screen =
        views::CreateDesktopScreen();
#endif

    base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);

#if BUILDFLAG(ENABLE_PIXEL_DIFF_TEST_SUPPORT)
    std::optional<ExamplesSkiaGoldPixelDiff> pixel_diff;
#endif
    views::AnyWidgetObserver widget_observer{
        views::test::AnyWidgetTestPasskey()};
    // If this app isn't a test, it shouldn't timeout.
    auto disable_timeout =
        std::make_unique<base::test::ScopedDisableRunLoopTimeout>();

    if (under_test) {
      // Enable the timeout since we're running in a test.
      disable_timeout.reset();
      views::AnyWidgetObserver::AnyWidgetCallback shown_callback =
          base::BindRepeating([](views::Widget* widget) {
            if (widget->GetName() == views::examples::kExamplesWidgetName) {
              widget->Close();
            }
          });
#if BUILDFLAG(ENABLE_PIXEL_DIFF_TEST_SUPPORT)
      if (ShouldRunPixelDiff()) {
        pixel_diff.emplace();
        pixel_diff->Init("ViewsExamples");
        shown_callback = base::BindRepeating(
            &ExamplesSkiaGoldPixelDiff::OnExamplesWindowShown,
            base::Unretained(&*pixel_diff));
      }
#endif
      widget_observer.set_shown_callback(std::move(shown_callback));
    }

    if (examples.empty()) {
      examples = CreateExampleDescriptors();
    }
    views::examples::ShowExamplesWindow(run_loop.QuitClosure(),
                                        std::move(examples),
                                        gfx::NativeWindow(), under_test);

    run_loop.Run();

#if BUILDFLAG(ENABLE_PIXEL_DIFF_TEST_SUPPORT)
    if (pixel_diff) {
      compare_result = pixel_diff->get_result();
    }
#endif

    if (!under_test) {
      ui::ResourceBundle::CleanupSharedInstance();
    }
  }

  ui::ShutdownInputMethod();

#if defined(USE_AURA)
  env.reset();
#endif

  ui::Clipboard::DestroyClipboardForCurrentThread();

  return compare_result;
}

}  // namespace views::examples
