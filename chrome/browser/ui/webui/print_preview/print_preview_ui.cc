// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/print_preview/print_preview_ui.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/lazy_instance.h"
#include "base/memory/ref_counted_memory.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/pdf/pdf_extension_util.h"
#include "chrome/browser/printing/background_printing_manager.h"
#include "chrome/browser/printing/pdf_nup_converter_client.h"
#include "chrome/browser/printing/print_job_manager.h"
#include "chrome/browser/printing/print_preview_data_service.h"
#include "chrome/browser/printing/print_preview_dialog_controller.h"
#include "chrome/browser/printing/print_view_manager.h"
#include "chrome/browser/printing/printer_query.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/desktop_browser_window_capabilities.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/webui/metrics_handler.h"
#include "chrome/browser/ui/webui/plural_string_handler.h"
#include "chrome/browser/ui/webui/print_preview/print_preview_handler.h"
#include "chrome/browser/ui/webui/print_preview/print_preview_utils.h"
#include "chrome/browser/ui/webui/theme_source.h"
#include "chrome/common/buildflags.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/print_preview_resources.h"
#include "chrome/grit/print_preview_resources_map.h"
#include "components/device_event_log/device_event_log.h"
#include "components/guest_view/browser/guest_view_base.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/prefs/pref_service.h"
#include "components/printing/browser/print_composite_client.h"
#include "components/printing/browser/print_manager_utils.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/tab_interface.h"
#include "components/user_manager/user_manager.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/url_data_source.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/common/url_constants.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "printing/buildflags/buildflags.h"
#include "printing/mojom/print.mojom.h"
#include "printing/nup_parameters.h"
#include "printing/print_job_constants.h"
#include "printing/printing_features.h"
#include "printing/printing_utils.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "ui/accessibility/ax_tree_update.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/webui/web_ui_util.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/size_conversions.h"
#include "ui/web_dialogs/web_dialog_delegate.h"
#include "ui/web_dialogs/web_dialog_ui.h"
#include "ui/webui/webui_util.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/webui/print_preview/print_preview_handler_chromeos.h"
#endif

#if !BUILDFLAG(OPTIMIZE_WEBUI)
#include "chrome/browser/ui/webui/managed_ui_handler.h"
#endif

#if BUILDFLAG(ENABLE_OOP_PRINTING)
#include "chrome/browser/printing/oop_features.h"
#include "chrome/browser/printing/print_backend_service_manager.h"
#endif

using content::WebContents;

namespace printing {

namespace {

#if BUILDFLAG(IS_CHROMEOS)
// If enabled, update the layout setting values in print preview based on the
// destination's page orientation capabilities.
BASE_FEATURE(kUsePageOrientationCapabilityInPrintPreview,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

#if BUILDFLAG(IS_MAC)
const char16_t kBasicPrintShortcut[] = u"(⌥⌘P)";
#elif !BUILDFLAG(IS_CHROMEOS)
const char16_t kBasicPrintShortcut[] = u"(Ctrl+Shift+P)";
#endif

constexpr char kInvalidArgsForDidStartPreview[] =
    "Invalid arguments for DidStartPreview";
constexpr char kInvalidPageIndexForDidPreviewPage[] =
    "Invalid page index for DidPreviewPage";
constexpr char kInvalidPageCountForMetafileReadyForPrinting[] =
    "Invalid page count for MetafileReadyForPrinting";

PrintPreviewUI::TestDelegate* g_test_delegate = nullptr;

// Returns true only for the first time it is called.
bool IsFirstInstanceSinceStartup() {
  static bool first_instance = true;
  bool first = first_instance;
  first_instance = false;
  return first;
}

void StopWorker(int document_cookie) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  if (document_cookie <= 0) {
    return;
  }
  scoped_refptr<PrintQueriesQueue> queue =
      g_browser_process->print_job_manager()->queue();
  std::unique_ptr<PrinterQuery> printer_query =
      queue->PopPrinterQuery(document_cookie);
}

bool IsValidPageIndex(uint32_t page_index, uint32_t page_count) {
  return page_index < page_count;
}

WebContents* GetInitiator(content::WebUI* web_ui) {
  auto* dialog_controller = PrintPreviewDialogController::GetInstance();
  CHECK(dialog_controller);
  return dialog_controller->GetInitiator(web_ui->GetWebContents());
}

// Mapping from PrintPreviewUI ID to print preview request ID.
using PrintPreviewRequestIdMap = base::flat_map<base::UnguessableToken, int>;

PrintPreviewRequestIdMap& GetPrintPreviewRequestIdMap() {
  static base::NoDestructor<PrintPreviewRequestIdMap> map;
  return *map;
}

void AddPrintPreviewStrings(content::WebUIDataSource* source) {
  static constexpr webui::LocalizedString kLocalizedStrings[] = {
      {"advancedSettingsDialogConfirm",
       IDS_PRINT_PREVIEW_ADVANCED_SETTINGS_DIALOG_CONFIRM},
      {"advancedSettingsDialogTitle",
       IDS_PRINT_PREVIEW_ADVANCED_SETTINGS_DIALOG_TITLE},
      {"advancedSettingsSearchBoxPlaceholder",
       IDS_PRINT_PREVIEW_ADVANCED_SETTINGS_SEARCH_BOX_PLACEHOLDER},
#if BUILDFLAG(IS_CHROMEOS)
      {"borderlessLabel", IDS_PRINT_PREVIEW_BORDERLESS_LABEL},
#endif
      {"bottom", IDS_PRINT_PREVIEW_BOTTOM_MARGIN_LABEL},
      {"cancel", IDS_CANCEL},
      {"clearSearch", IDS_CLEAR_SEARCH},
      {"copiesInstruction", IDS_PRINT_PREVIEW_COPIES_INSTRUCTION},
      {"copiesLabel", IDS_PRINT_PREVIEW_COPIES_LABEL},
      {"couldNotPrint", IDS_PRINT_PREVIEW_COULD_NOT_PRINT},
      {"customMargins", IDS_PRINT_PREVIEW_CUSTOM_MARGINS},
      {"defaultMargins", IDS_PRINT_PREVIEW_DEFAULT_MARGINS},
      {"destinationLabel", IDS_PRINT_PREVIEW_DESTINATION_LABEL},
      {"destinationSearchTitle", IDS_PRINT_PREVIEW_DESTINATION_SEARCH_TITLE},
      {"dpiItemLabel", IDS_PRINT_PREVIEW_DPI_ITEM_LABEL},
      {"dpiLabel", IDS_PRINT_PREVIEW_DPI_LABEL},
      {"examplePageRangeText", IDS_PRINT_PREVIEW_EXAMPLE_PAGE_RANGE_TEXT},
      {"extensionDestinationIconTooltip",
       IDS_PRINT_PREVIEW_EXTENSION_DESTINATION_ICON_TOOLTIP},
      {"goBackButton", IDS_PRINT_PREVIEW_BUTTON_GO_BACK},
      {"invalidPrinterSettings", IDS_PRINT_PREVIEW_INVALID_PRINTER_SETTINGS},
      {"layoutLabel", IDS_PRINT_PREVIEW_LAYOUT_LABEL},
      {"left", IDS_PRINT_PREVIEW_LEFT_MARGIN_LABEL},
      {"loading", IDS_PRINT_PREVIEW_LOADING},
      {"manage", IDS_PRINT_PREVIEW_MANAGE},
#if BUILDFLAG(IS_CHROMEOS)
      {"managePrintersLabel", IDS_PRINT_PREVIEW_MANAGE_PRINTERS_LABEL},
#endif
      {"managedSettings", IDS_PRINT_PREVIEW_MANAGED_SETTINGS_TEXT},
      {"marginsLabel", IDS_PRINT_PREVIEW_MARGINS_LABEL},
      {"mediaSizeLabel", IDS_PRINT_PREVIEW_MEDIA_SIZE_LABEL},
#if BUILDFLAG(IS_CHROMEOS)
      {"mediaTypeLabel", IDS_PRINT_PREVIEW_MEDIA_TYPE_LABEL},
#endif
      {"minimumMargins", IDS_PRINT_PREVIEW_MINIMUM_MARGINS},
      {"moreOptionsLabel", IDS_MORE_OPTIONS_LABEL},
      {"newShowAdvancedOptions", IDS_PRINT_PREVIEW_NEW_SHOW_ADVANCED_OPTIONS},
      {"noAdvancedSettingsMatchSearchHint",
       IDS_PRINT_PREVIEW_NO_ADVANCED_SETTINGS_MATCH_SEARCH_HINT},
      {"noDestinationsMessage", IDS_PRINT_PREVIEW_NO_DESTINATIONS_MESSAGE},
      {"noMargins", IDS_PRINT_PREVIEW_NO_MARGINS},
      {"nonIsotropicDpiItemLabel",
       IDS_PRINT_PREVIEW_NON_ISOTROPIC_DPI_ITEM_LABEL},
      {"optionActualSize", IDS_PRINT_PREVIEW_OPTION_ACTUAL_SIZE},
      {"optionAllPages", IDS_PRINT_PREVIEW_OPTION_ALL_PAGES},
      {"optionBackgroundColorsAndImages",
       IDS_PRINT_PREVIEW_OPTION_BACKGROUND_COLORS_AND_IMAGES},
      {"optionBw", IDS_PRINT_PREVIEW_OPTION_BW},
      {"optionCollate", IDS_PRINT_PREVIEW_OPTION_COLLATE},
      {"optionColor", IDS_PRINT_PREVIEW_OPTION_COLOR},
      {"optionCustomPages", IDS_PRINT_PREVIEW_OPTION_CUSTOM_PAGES},
      {"optionCustomScaling", IDS_PRINT_PREVIEW_OPTION_CUSTOM_SCALING},
      {"optionDefaultScaling", IDS_PRINT_PREVIEW_OPTION_DEFAULT_SCALING},
      {"optionEvenPages", IDS_PRINT_PREVIEW_OPTION_EVEN_PAGES},
      {"optionFitToPage", IDS_PRINT_PREVIEW_OPTION_FIT_TO_PAGE},
      {"optionFitToPaper", IDS_PRINT_PREVIEW_OPTION_FIT_TO_PAPER},
      {"optionHeaderFooter", IDS_PRINT_PREVIEW_OPTION_HEADER_FOOTER},
      {"optionLandscape", IDS_PRINT_PREVIEW_OPTION_LANDSCAPE},
      {"optionLongEdge", IDS_PRINT_PREVIEW_OPTION_LONG_EDGE},
      {"optionOddPages", IDS_PRINT_PREVIEW_OPTION_ODD_PAGES},
      {"optionPortrait", IDS_PRINT_PREVIEW_OPTION_PORTRAIT},
      {"optionRasterize", IDS_PRINT_PREVIEW_OPTION_RASTERIZE},
      {"optionSelectionOnly", IDS_PRINT_PREVIEW_OPTION_SELECTION_ONLY},
      {"optionShortEdge", IDS_PRINT_PREVIEW_OPTION_SHORT_EDGE},
      {"optionTwoSided", IDS_PRINT_PREVIEW_OPTION_TWO_SIDED},
      {"optionsLabel", IDS_PRINT_PREVIEW_OPTIONS_LABEL},
      {"pageDescription", IDS_PRINT_PREVIEW_DESCRIPTION},
      {"pageRangeLimitInstructionWithValue",
       IDS_PRINT_PREVIEW_PAGE_RANGE_LIMIT_INSTRUCTION_WITH_VALUE},
      {"pageRangeSyntaxInstruction",
       IDS_PRINT_PREVIEW_PAGE_RANGE_SYNTAX_INSTRUCTION},
      {"pagesLabel", IDS_PRINT_PREVIEW_PAGES_LABEL},
      {"pagesPerSheetLabel", IDS_PRINT_PREVIEW_PAGES_PER_SHEET_LABEL},
      {"previewFailed", IDS_PRINT_PREVIEW_FAILED},
      {"printOnBothSidesLabel", IDS_PRINT_PREVIEW_PRINT_ON_BOTH_SIDES_LABEL},
      {"printButton", IDS_PRINT_PREVIEW_PRINT_BUTTON},
      {"printDestinationsTitle", IDS_PRINT_PREVIEW_PRINT_DESTINATIONS_TITLE},
#if BUILDFLAG(IS_CHROMEOS)
      {"printerSetupInfoMessageDetailNoPrintersText",
       IDS_PRINT_PREVIEW_PRINTER_SETUP_INFO_MESSAGE_DETAIL_NO_PRINTERS_TEXT},
      {"printerSetupInfoMessageDetailPrinterOfflineText",
       IDS_PRINT_PREVIEW_PRINTER_SETUP_INFO_MESSAGE_DETAIL_PRINTER_OFFLINE_TEXT},
      {"printerSetupInfoMessageHeadingNoPrintersText",
       IDS_PRINT_PREVIEW_PRINTER_SETUP_INFO_MESSAGE_HEADING_NO_PRINTERS_TEXT},
      {"printerSetupInfoMessageHeadingPrinterOfflineText",
       IDS_PRINT_PREVIEW_PRINTER_SETUP_INFO_MESSAGE_HEADING_PRINTER_OFFLINE_TEXT},
      {"printToGoogleDrive", IDS_PRINT_PREVIEW_PRINT_TO_GOOGLE_DRIVE},
#endif
      {"printToPDF", IDS_PRINT_PREVIEW_PRINT_TO_PDF},
      {"printing", IDS_PRINT_PREVIEW_PRINTING},
#if BUILDFLAG(IS_CHROMEOS)
      {"resolveExtensionUSBDialogTitle",
       IDS_PRINT_PREVIEW_RESOLVE_EXTENSION_USB_DIALOG_TITLE},
      {"resolveExtensionUSBErrorMessage",
       IDS_PRINT_PREVIEW_RESOLVE_EXTENSION_USB_ERROR_MESSAGE},
      {"resolveExtensionUSBPermissionMessage",
       IDS_PRINT_PREVIEW_RESOLVE_EXTENSION_USB_PERMISSION_MESSAGE},
#endif
      {"right", IDS_PRINT_PREVIEW_RIGHT_MARGIN_LABEL},
      {"saveButton", IDS_PRINT_PREVIEW_SAVE_BUTTON},
      {"saving", IDS_PRINT_PREVIEW_SAVING},
      {"scalingInstruction", IDS_PRINT_PREVIEW_SCALING_INSTRUCTION},
      {"scalingLabel", IDS_PRINT_PREVIEW_SCALING_LABEL},
      {"searchBoxPlaceholder", IDS_PRINT_PREVIEW_SEARCH_BOX_PLACEHOLDER},
      {"searchResultBubbleText", IDS_SEARCH_RESULT_BUBBLE_TEXT},
      {"searchResultsBubbleText", IDS_SEARCH_RESULTS_BUBBLE_TEXT},
      {"selectButton", IDS_PRINT_PREVIEW_BUTTON_SELECT},
      {"seeMoreButton", IDS_PRINT_PREVIEW_SEE_MORE_BUTTON},
      {"seeMoreDestinationsLabel",
       IDS_PRINT_PREVIEW_SEE_MORE_DESTINATIONS_LABEL},
#if BUILDFLAG(IS_CHROMEOS)
      {"serverSearchBoxPlaceholder",
       IDS_PRINT_PREVIEW_SERVER_SEARCH_BOX_PLACEHOLDER},
#endif
      {"title", IDS_PRINT_PREVIEW_TITLE},
      {"top", IDS_PRINT_PREVIEW_TOP_MARGIN_LABEL},
#if BUILDFLAG(IS_CHROMEOS)
      {"configuringFailedText", IDS_PRINT_CONFIGURING_FAILED_TEXT},
      {"configuringInProgressText", IDS_PRINT_CONFIGURING_IN_PROGRESS_TEXT},
      {"optionPin", IDS_PRINT_PREVIEW_OPTION_PIN},
      {"pinErrorMessage", IDS_PRINT_PREVIEW_PIN_ERROR_MESSAGE},
      {"pinPlaceholder", IDS_PRINT_PREVIEW_PIN_PLACEHOLDER},
      {"printerEulaURL", IDS_PRINT_PREVIEW_EULA_URL},
      {"printerStatusDeviceError",
       IDS_PRINT_PREVIEW_PRINTER_STATUS_DEVICE_ERROR},
      {"printerStatusDoorOpen", IDS_PRINT_PREVIEW_PRINTER_STATUS_DOOR_OPEN},
      {"printerStatusLowOnInk", IDS_PRINT_PREVIEW_PRINTER_STATUS_LOW_ON_INK},
      {"printerStatusLowOnPaper",
       IDS_PRINT_PREVIEW_PRINTER_STATUS_LOW_ON_PAPER},
      {"printerStatusOutOfInk", IDS_PRINT_PREVIEW_PRINTER_STATUS_OUT_OF_INK},
      {"printerStatusOutOfPaper",
       IDS_PRINT_PREVIEW_PRINTER_STATUS_OUT_OF_PAPER},
      {"printerStatusOutputAlmostFull",
       IDS_PRINT_PREVIEW_PRINTER_STATUS_OUPUT_ALMOST_FULL},
      {"printerStatusOutputFull", IDS_PRINT_PREVIEW_PRINTER_STATUS_OUPUT_FULL},
      {"printerStatusPaperJam", IDS_PRINT_PREVIEW_PRINTER_STATUS_PAPER_JAM},
      {"printerStatusPaused", IDS_PRINT_PREVIEW_PRINTER_STATUS_PAUSED},
      {"printerStatusPrinterQueueFull",
       IDS_PRINT_PREVIEW_PRINTER_STATUS_PRINTER_QUEUE_FULL},
      {"printerStatusPrinterUnreachable",
       IDS_PRINT_PREVIEW_PRINTER_STATUS_PRINTER_UNREACHABLE},
      {"printerStatusStopped", IDS_PRINT_PREVIEW_PRINTER_STATUS_STOPPED},
      {"printerStatusTrayMissing",
       IDS_PRINT_PREVIEW_PRINTER_STATUS_TRAY_MISSING},
#endif
#if BUILDFLAG(IS_MAC)
      {"openPdfInPreviewOption", IDS_PRINT_PREVIEW_OPEN_PDF_IN_PREVIEW_APP},
      {"openingPDFInPreview", IDS_PRINT_PREVIEW_OPENING_PDF_IN_PREVIEW_APP},
#endif
  };
  source->AddLocalizedStrings(kLocalizedStrings);

#if !BUILDFLAG(IS_CHROMEOS)
  const std::u16string shortcut_text(kBasicPrintShortcut);
  source->AddString("systemDialogOption",
                    l10n_util::GetStringFUTF16(
                        IDS_PRINT_PREVIEW_SYSTEM_DIALOG_OPTION, shortcut_text));
#endif

  // Register strings for the PDF viewer, so that $i18n{} replacements work.
  base::DictValue pdf_strings = pdf_extension_util::GetStrings(
      pdf_extension_util::PdfViewerContext::kPrintPreview);
  source->AddLocalizedStrings(pdf_strings);
}

void AddPrintPreviewFlags(content::WebUIDataSource* source, Profile* profile) {
#if BUILDFLAG(IS_CHROMEOS)
  source->AddBoolean("useSystemDefaultPrinter", false);
#else
  bool system_default_printer = profile->GetPrefs()->GetBoolean(
      prefs::kPrintPreviewUseSystemDefaultPrinter);
  source->AddBoolean("useSystemDefaultPrinter", system_default_printer);
#endif

  source->AddBoolean("alignPdfDefaultPrintSettingsWithHTML",
                     base::FeatureList::IsEnabled(
                         features::kAlignPdfDefaultPrintSettingsWithHTML));

  source->AddBoolean(
      "isEnterpriseManaged",
      policy::ManagementServiceFactory::GetForPlatform()->IsManaged());

#if BUILDFLAG(IS_CHROMEOS)
  source->AddBoolean("isBorderlessPrintingEnabled", true);
  source->AddBoolean("isUsePageOrientationCapabilityInPrintPreviewEnabled",
                     base::FeatureList::IsEnabled(
                         kUsePageOrientationCapabilityInPrintPreview));
#endif
}

void SetupPrintPreviewPlugin(content::WebUIDataSource* source) {
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::ChildSrc,
      "child-src 'self' chrome-untrusted://print;");
  source->DisableDenyXFrameOptions();
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::ObjectSrc,
      "object-src chrome-untrusted://print;");
}

void CreateAndAddPrintPreviewUISource(Profile* profile) {
  content::WebUIDataSource* source = content::WebUIDataSource::CreateAndAdd(
      profile, chrome::kChromeUIPrintHost);
  webui::SetupWebUIDataSource(source, kPrintPreviewResources,
                              IDR_PRINT_PREVIEW_PRINT_PREVIEW_HTML);
  // Add TrustedTypes policy for creating the PDF plugin.
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::TrustedTypes,
      base::StrCat({webui::kDefaultTrustedTypesPolicies,
                    " print-preview-plugin-loader;"}));
  AddPrintPreviewStrings(source);
  source->AddResourcePaths(pdf_extension_util::GetResources(
      pdf_extension_util::PdfViewerContext::kPrintPreview));
  SetupPrintPreviewPlugin(source);
  AddPrintPreviewFlags(source, profile);
}

PrintPreviewHandler* CreatePrintPreviewHandlers(content::WebUI* web_ui) {
  auto handler = std::make_unique<PrintPreviewHandler>();
  PrintPreviewHandler* handler_ptr = handler.get();
#if BUILDFLAG(IS_CHROMEOS)
  web_ui->AddMessageHandler(std::make_unique<PrintPreviewHandlerChromeOS>());
#endif
  web_ui->AddMessageHandler(std::move(handler));
  web_ui->AddMessageHandler(std::make_unique<MetricsHandler>());

  // Add a handler to provide pluralized strings.
  auto plural_string_handler = std::make_unique<PluralStringHandler>();
  plural_string_handler->AddLocalizedString(
      "printPreviewPageSummaryLabel", IDS_PRINT_PREVIEW_PAGE_SUMMARY_LABEL);
  plural_string_handler->AddLocalizedString(
      "printPreviewSheetSummaryLabel", IDS_PRINT_PREVIEW_SHEET_SUMMARY_LABEL);
#if BUILDFLAG(IS_CHROMEOS)
  plural_string_handler->AddLocalizedString(
      "sheetsLimitErrorMessage", IDS_PRINT_PREVIEW_SHEETS_LIMIT_ERROR_MESSAGE);
#endif
  web_ui->AddMessageHandler(std::move(plural_string_handler));

  return handler_ptr;
}

// Checks if the print source is modifiable (HTML) or not (PDF).
bool IsSourceModifiable(content::WebUI* web_ui) {
  auto* dialog_controller = PrintPreviewDialogController::GetInstance();
  CHECK(dialog_controller);
  std::optional<bool> maybe_is_pdf =
      dialog_controller->IsPrintingPdf(web_ui->GetWebContents());
  CHECK(maybe_is_pdf.has_value());
  return !maybe_is_pdf.value();
}

// Validates the metafile configuration.
// If the compositor is active:
// - Modifiable (HTML) content must NOT have a valid metafile parameter during
//   the MetafileReadyForPrinting IPC because the document is composed
//   page-by-page in prior IPCs.
// - Non-modifiable (PDF) content MUST have a valid metafile because it is
//   composed all at once before sending to the printer preview.
bool IsValidMetafile(bool compositor_active,
                     bool is_modifiable,
                     bool has_valid_metafile) {
  if (compositor_active) {
    return has_valid_metafile != is_modifiable;
  }
  return has_valid_metafile;
}

BrowserWindowInterface* ResolveBrowserWindow(WebContents* initiator) {
  if (!initiator) {
    return nullptr;
  }
  WebContents* top_level = guest_view::GuestViewBase::GetTopLevelWebContents(
      initiator->GetResponsibleWebContents());
  if (!top_level) {
    return nullptr;
  }
  if (auto* tab = tabs::TabInterface::MaybeGetFromContents(top_level)) {
    return tab->GetBrowserWindowInterface();
  }
  return nullptr;
}

bool IsEligibleBrowserForCuj(BrowserWindowInterface* browser_window) {
  if (!browser_window) {
    return false;
  }
  Profile* profile = browser_window->GetProfile();
  return profile && profile->IsRegularProfile() &&
         browser_window->GetType() == BrowserWindowInterface::Type::TYPE_NORMAL;
}

bool IsBrowserClosing(BrowserWindowInterface* browser_window) {
  if (!browser_window || browser_window->IsDeleteScheduled()) {
    return true;
  }
  if (TabStripModel* tab_strip_model = browser_window->GetTabStripModel();
      tab_strip_model && tab_strip_model->closing_all()) {
    return true;
  }
  if (DesktopBrowserWindowCapabilities* capabilities =
          browser_window->capabilities();
      capabilities && capabilities->IsAttemptingToCloseBrowser()) {
    return true;
  }
  return false;
}

std::optional<ui::CustomElementEventType> OutcomeToCujEvent(
    PrintPreviewUI::CujOutcome outcome) {
  switch (outcome) {
    case PrintPreviewUI::CujOutcome::kPrintInitiated:
      return kPrintPreviewPrintInitiatedEventId;
    case PrintPreviewUI::CujOutcome::kCancelled:
      return kPrintPreviewCancelledEventId;
    case PrintPreviewUI::CujOutcome::kPreviewFailed:
      return kPrintPreviewFailedEventId;
    case PrintPreviewUI::CujOutcome::kInitiatorClosed:
      return kPrintPreviewInitiatorClosedEventId;
    case PrintPreviewUI::CujOutcome::kSystemDialogFallback:
    case PrintPreviewUI::CujOutcome::kPolicyBlocked:
      return std::nullopt;
  }
  NOTREACHED();
}

void EmitCujEventOnBrowser(BrowserWindowInterface* browser_window,
                           ui::CustomElementEventType event_type) {
  if (!IsEligibleBrowserForCuj(browser_window) ||
      IsBrowserClosing(browser_window)) {
    return;
  }
  if (auto* browser_elements = BrowserElements::From(browser_window)) {
    browser_elements->NotifyEvent(kBrowserViewElementId, event_type);
  }
}

}  // namespace

PrintPreviewUIConfig::PrintPreviewUIConfig()
    : DefaultWebUIConfig(content::kChromeUIScheme, chrome::kChromeUIPrintHost) {
}

bool PrintPreviewUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  Profile* profile = Profile::FromBrowserContext(browser_context);
  bool disabled = profile->GetPrefs()->GetBoolean(prefs::kPrintPreviewDisabled);
  return !disabled;
}

bool PrintPreviewUIConfig::ShouldHandleURL(const GURL& url) {
  return url.path() == "/" || url.path() == "/test_loader.html";
}

PrintPreviewUIConfig::~PrintPreviewUIConfig() = default;

WEB_UI_CONTROLLER_TYPE_IMPL(PrintPreviewUI)

class PrintPreviewUI::CujTracker {
 public:
  static std::unique_ptr<CujTracker> CreateAndMaybeEmitEvent(
      WebContents* initiator) {
    const bool silent_printing = g_browser_process &&
                                 g_browser_process->local_state() &&
                                 SilentPrintingEnabled();
    BrowserWindowInterface* browser_window =
        silent_printing ? nullptr : ResolveBrowserWindow(initiator);
    if (!IsEligibleBrowserForCuj(browser_window) ||
        IsBrowserClosing(browser_window)) {
      return nullptr;
    }

    auto tracker = std::make_unique<CujTracker>(initiator, browser_window);
    EmitCujEventOnBrowser(browser_window, kPrintPreviewOpenedEventId);
    return tracker;
  }

  CujTracker(WebContents* initiator, BrowserWindowInterface* browser_window)
      : initiator_(initiator->GetWeakPtr()),
        browser_window_(browser_window),
        browser_did_close_subscription_(browser_window->RegisterBrowserDidClose(
            base::BindRepeating(&CujTracker::OnBrowserDidClose,
                                base::Unretained(this)))) {}
  CujTracker(const CujTracker&) = delete;
  CujTracker& operator=(const CujTracker&) = delete;
  ~CujTracker() {
    // Record `kCancelled` if the preview dialog is destroyed without a prior
    // CUJ outcome (e.g., Esc / Cmd+. / WebUI `dialogClose(false)`), or
    // `kInitiatorClosed` if its initiator is already destroyed or being
    // destroyed.
    if (!outcome_emitted_) {
      const CujOutcome outcome = (!initiator_ || initiator_->IsBeingDestroyed())
                                     ? CujOutcome::kInitiatorClosed
                                     : CujOutcome::kCancelled;
      RecordOutcome(outcome);
    }
  }

  void RecordOutcome(CujOutcome outcome) {
    if (outcome_emitted_) {
      return;
    }
    outcome_emitted_ = true;

    std::optional<ui::CustomElementEventType> event_type =
        OutcomeToCujEvent(outcome);
    if (!event_type.has_value()) {
      return;
    }

    if (BrowserWindowInterface* current_window =
            ResolveBrowserWindow(initiator_.get());
        current_window && IsBrowserClosing(current_window)) {
      return;
    }
    EmitCujEventOnBrowser(browser_window_.get(), *event_type);
  }

 private:
  void OnBrowserDidClose(BrowserWindowInterface* browser) {
    if (browser_window_ == browser) {
      browser_window_ = nullptr;
      browser_did_close_subscription_ = {};
    }
  }

  base::WeakPtr<content::WebContents> initiator_;
  raw_ptr<BrowserWindowInterface> browser_window_;
  bool outcome_emitted_ = false;
  base::CallbackListSubscription browser_did_close_subscription_;
};

PrintPreviewUI::PrintPreviewUI(content::WebUI* web_ui,
                               std::unique_ptr<PrintPreviewHandler> handler)
    : ConstrainedWebDialogUI(web_ui),
      initial_preview_start_time_(base::TimeTicks::Now()),
      first_print_usage_since_startup_(IsFirstInstanceSinceStartup()),
      handler_(handler.get()) {
  web_ui->AddMessageHandler(std::move(handler));

#if BUILDFLAG(ENABLE_OOP_PRINTING)
  RegisterPrintBackendServiceManagerClient();
#endif
}

PrintPreviewUI::PrintPreviewUI(content::WebUI* web_ui)
    : ConstrainedWebDialogUI(web_ui),
      initial_preview_start_time_(base::TimeTicks::Now()),
      first_print_usage_since_startup_(IsFirstInstanceSinceStartup()),
      handler_(CreatePrintPreviewHandlers(web_ui)) {
  // Allow requests to URLs like chrome-untrusted://print/.
  web_ui->AddRequestableScheme(content::kChromeUIUntrustedScheme);

  // Set up the chrome://print/ data source.
  Profile* profile = Profile::FromWebUI(web_ui);
  CreateAndAddPrintPreviewUISource(profile);

  // Set up the chrome://theme/ source.
  content::URLDataSource::Add(profile, std::make_unique<ThemeSource>(profile));

#if BUILDFLAG(ENABLE_OOP_PRINTING)
  RegisterPrintBackendServiceManagerClient();
#endif
}

PrintPreviewUI::~PrintPreviewUI() {
#if BUILDFLAG(ENABLE_OOP_PRINTING)
  UnregisterPrintBackendServiceManagerClient();
#endif
  ClearPreviewUIId();
}

#if BUILDFLAG(ENABLE_OOP_PRINTING)
void PrintPreviewUI::RegisterPrintBackendServiceManagerClient() {
  if (IsOopPrintingEnabled()) {
    service_manager_client_id_ =
        PrintBackendServiceManager::GetInstance().RegisterQueryClient();
  }
}

void PrintPreviewUI::UnregisterPrintBackendServiceManagerClient() {
  if (IsOopPrintingEnabled()) {
    PrintBackendServiceManager::GetInstance().UnregisterClient(
        service_manager_client_id_);
  }
}
#endif  // BUILDFLAG(ENABLE_OOP_PRINTING)

mojo::PendingAssociatedRemote<mojom::PrintPreviewUI>
PrintPreviewUI::BindPrintPreviewUI() {
  return receiver_.BindNewEndpointAndPassRemote();
}

bool PrintPreviewUI::IsBound() const {
  return receiver_.is_bound();
}

void PrintPreviewUI::ClearPreviewUIId() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);

  if (id_.is_empty()) {
    return;
  }

  receiver_.reset();
  PrintPreviewDataService::GetInstance()->RemoveEntry(id_);
  GetPrintPreviewRequestIdMap().erase(id_);
  id_ = base::UnguessableToken();
}

scoped_refptr<base::RefCountedMemory>
PrintPreviewUI::GetPrintPreviewDataForIndex(int index) const {
  return PrintPreviewDataService::GetInstance()->GetDataEntry(id_, index);
}

void PrintPreviewUI::SetPrintPreviewDataForIndex(
    int index,
    scoped_refptr<base::RefCountedMemory> data) {
  PrintPreviewDataService::GetInstance()->SetDataEntry(id_, index,
                                                       std::move(data));
}

void PrintPreviewUI::ClearAllPreviewData() {
  PrintPreviewDataService::GetInstance()->RemoveEntry(id_);
}

void PrintPreviewUI::NotifyUIPreviewPageReady(
    uint32_t page_index,
    int request_id,
    scoped_refptr<base::RefCountedMemory> data_bytes) {
  if (!data_bytes || !data_bytes->size()) {
    return;
  }

  // Don't bother notifying the UI if this request has been cancelled already.
  if (ShouldCancelRequest(id_, request_id)) {
    return;
  }

  CHECK_NE(page_index, kInvalidPageIndex, base::NotFatalUntil::M162);
  SetPrintPreviewDataForIndex(base::checked_cast<int>(page_index),
                              std::move(data_bytes));

  if (g_test_delegate) {
    g_test_delegate->DidRenderPreviewPage(web_ui()->GetWebContents());
  }
  handler_->SendPagePreviewReady(base::checked_cast<int>(page_index), id_,
                                 request_id);
}

void PrintPreviewUI::NotifyUIPreviewDocumentReady(
    int request_id,
    scoped_refptr<base::RefCountedMemory> data_bytes) {
  if (!data_bytes || !data_bytes->size()) {
    return;
  }

  // Don't bother notifying the UI if this request has been cancelled already.
  if (ShouldCancelRequest(id_, request_id)) {
    return;
  }

  if (!initial_preview_start_time_.is_null()) {
    base::TimeDelta display_time =
        base::TimeTicks::Now() - initial_preview_start_time_;
    base::UmaHistogramTimes("PrintPreview.InitialDisplayTime", display_time);
    base::UmaHistogramCustomTimes("PrintPreview.InitialDisplayTime.LongTimes",
                                  display_time,
                                  /*min=*/base::Seconds(10),
                                  /*max=*/base::Seconds(60), /*buckets=*/50);
    if (first_print_usage_since_startup_) {
      base::UmaHistogramTimes("PrintPreview.InitialDisplayTimeFirstPrint",
                              display_time);
      base::UmaHistogramCustomTimes(
          "PrintPreview.InitialDisplayTimeFirstPrint.LongTimes", display_time,
          /*min=*/base::Seconds(10), /*max=*/base::Seconds(60),
          /*buckets=*/50);
    }
    initial_preview_start_time_ = base::TimeTicks();
  }

  if (g_test_delegate) {
    g_test_delegate->PreviewDocumentReady(web_ui()->GetWebContents(),
                                          *data_bytes);
  }

  SetPrintPreviewDataForIndex(COMPLETE_PREVIEW_DOCUMENT_INDEX,
                              std::move(data_bytes));
  handler_->OnPrintPreviewReady(id_, request_id);
}

bool PrintPreviewUI::ShouldUseCompositor() const {
  return IsOopifEnabled();
}

void PrintPreviewUI::OnCompositePdfPageDone(
    uint32_t page_index,
    int document_cookie,
    int32_t request_id,
    mojom::PrintCompositor::Status status,
    base::ReadOnlySharedMemoryRegion region) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);

  if (ShouldCancelRequest(id_, request_id)) {
    return;
  }

  if (status != mojom::PrintCompositor::Status::kSuccess) {
    DLOG(ERROR) << "Compositing pdf failed with error " << status;
    OnPrintPreviewFailed(request_id);
    return;
  }

  if (pages_per_sheet_ == 1) {
    NotifyUIPreviewPageReady(
        page_index, request_id,
        base::RefCountedSharedMemoryMapping::CreateFromWholeRegion(region));
  } else {
    AddPdfPageForNupConversion(std::move(region));
    uint32_t current_page_index = GetPageToNupConvertIndex(page_index);
    if (current_page_index == kInvalidPageIndex) {
      return;
    }

    if (((current_page_index + 1) % pages_per_sheet_) == 0 ||
        LastPageComposited(page_index)) {
      uint32_t new_page_index =
          base::checked_cast<uint32_t>(current_page_index / pages_per_sheet_);
      CHECK_NE(new_page_index, kInvalidPageIndex, base::NotFatalUntil::M162);
      std::vector<base::ReadOnlySharedMemoryRegion> pdf_page_regions =
          TakePagesForNupConvert();

      gfx::Rect printable_rect =
          PageSetup::GetSymmetricalPrintableArea(page_size(), printable_area());
      if (printable_rect.IsEmpty()) {
        return;
      }

      WebContents* web_contents = GetInitiator(web_ui());
      if (!web_contents) {
        return;
      }

      auto* client = PdfNupConverterClient::FromWebContents(web_contents);
      CHECK(client, base::NotFatalUntil::M162);
      client->DoNupPdfConvert(
          document_cookie, pages_per_sheet_, page_size(), printable_rect,
          std::move(pdf_page_regions),
          mojo::WrapCallbackWithDefaultInvokeIfNotRun(
              base::BindOnce(&PrintPreviewUI::OnNupPdfConvertDone,
                             weak_ptr_factory_.GetWeakPtr(), new_page_index,
                             request_id),
              mojom::PdfNupConverter::Status::CONVERSION_FAILURE,
              base::ReadOnlySharedMemoryRegion()));
    }
  }
}

void PrintPreviewUI::OnNupPdfConvertDone(
    uint32_t page_index,
    int32_t request_id,
    mojom::PdfNupConverter::Status status,
    base::ReadOnlySharedMemoryRegion region) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  if (status != mojom::PdfNupConverter::Status::SUCCESS) {
    DLOG(ERROR) << "Nup pdf page conversion failed with error " << status;
    OnPrintPreviewFailed(request_id);
    return;
  }

  NotifyUIPreviewPageReady(
      page_index, request_id,
      base::RefCountedSharedMemoryMapping::CreateFromWholeRegion(region));
}

void PrintPreviewUI::OnCompositeToPdfDone(
    int document_cookie,
    int32_t request_id,
    mojom::PrintCompositor::Status status,
    base::ReadOnlySharedMemoryRegion region) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);

  if (ShouldCancelRequest(id_, request_id)) {
    return;
  }

  if (status != mojom::PrintCompositor::Status::kSuccess) {
    DLOG(ERROR) << "Completion of document to pdf failed with error " << status;
    OnPrintPreviewFailed(request_id);
    return;
  }

  // For non-modifiable content (PDF), N-up conversion has already been handled
  // in the renderer by PDFiumPrint. Thus, only modifiable content needs N-up
  // conversion here.
  if (pages_per_sheet_ == 1 || !IsSourceModifiable(web_ui())) {
    NotifyUIPreviewDocumentReady(
        request_id,
        base::RefCountedSharedMemoryMapping::CreateFromWholeRegion(region));
  } else {
    WebContents* web_contents = GetInitiator(web_ui());
    if (!web_contents) {
      return;
    }

    auto* client = PdfNupConverterClient::FromWebContents(web_contents);
    CHECK(client, base::NotFatalUntil::M162);

    gfx::Rect printable_rect =
        PageSetup::GetSymmetricalPrintableArea(page_size_, printable_area_);
    if (printable_rect.IsEmpty()) {
      return;
    }

    client->DoNupPdfDocumentConvert(
        document_cookie, pages_per_sheet_, page_size_, printable_rect,
        std::move(region),
        mojo::WrapCallbackWithDefaultInvokeIfNotRun(
            base::BindOnce(&PrintPreviewUI::OnNupPdfDocumentConvertDone,
                           weak_ptr_factory_.GetWeakPtr(), request_id),
            mojom::PdfNupConverter::Status::CONVERSION_FAILURE,
            base::ReadOnlySharedMemoryRegion()));
  }
}

void PrintPreviewUI::OnPrepareForDocumentToPdfDone(
    int32_t request_id,
    mojom::PrintCompositor::Status status) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);

  if (ShouldCancelRequest(id_, request_id)) {
    return;
  }

  if (status != mojom::PrintCompositor::Status::kSuccess) {
    OnPrintPreviewFailed(request_id);
  }
}

void PrintPreviewUI::OnNupPdfDocumentConvertDone(
    int32_t request_id,
    mojom::PdfNupConverter::Status status,
    base::ReadOnlySharedMemoryRegion region) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  if (status != mojom::PdfNupConverter::Status::SUCCESS) {
    DLOG(ERROR) << "Nup pdf document convert failed with error " << status;
    OnPrintPreviewFailed(request_id);
    return;
  }
  NotifyUIPreviewDocumentReady(
      request_id,
      base::RefCountedSharedMemoryMapping::CreateFromWholeRegion(region));
}

void PrintPreviewUI::SetInitiatorTitle(const std::u16string& job_title) {
  initiator_title_ = job_title;
}

bool PrintPreviewUI::LastPageComposited(uint32_t page_index) const {
  if (pages_to_render_.empty()) {
    return false;
  }

  return page_index == pages_to_render_.back();
}

uint32_t PrintPreviewUI::GetPageToNupConvertIndex(uint32_t page_index) const {
  for (size_t i = 0; i < pages_to_render_.size(); ++i) {
    if (page_index == pages_to_render_[i]) {
      return i;
    }
  }
  return kInvalidPageIndex;
}

std::vector<base::ReadOnlySharedMemoryRegion>
PrintPreviewUI::TakePagesForNupConvert() {
  return std::move(pages_for_nup_convert_);
}

void PrintPreviewUI::AddPdfPageForNupConversion(
    base::ReadOnlySharedMemoryRegion pdf_page) {
  pages_for_nup_convert_.push_back(std::move(pdf_page));
}

// static
bool PrintPreviewUI::ShouldCancelRequest(
    const base::UnguessableToken& preview_ui_id,
    int request_id) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);

  if (preview_ui_id.is_empty()) {
    return true;
  }

  auto& map = GetPrintPreviewRequestIdMap();
  auto it = map.find(preview_ui_id);
  return it == map.end() || request_id != it->second;
}

base::UnguessableToken PrintPreviewUI::GetIDForPrintPreviewUI() const {
  return id_;
}

void PrintPreviewUI::OnPrintPreviewDialogClosed() {
  // Called from `PrintPreviewDialogController::RenderProcessGone()` while the
  // dialog is alive (including during background printing, which also aborts),
  // so record a failure.
  RecordCujOutcome(CujOutcome::kPreviewFailed);
  WebContents* preview_dialog = web_ui()->GetWebContents();
  BackgroundPrintingManager* background_printing_manager =
      g_browser_process->background_printing_manager();
  if (background_printing_manager->HasPrintPreviewDialog(preview_dialog)) {
    return;
  }
  OnClosePrintPreviewDialog();
}

void PrintPreviewUI::OnInitiatorClosed() {
  RecordCujOutcome(CujOutcome::kInitiatorClosed);
  // Should only get here if the initiator was still tracked by the Print
  // Preview Dialog Controller, so the print job has not yet been sent.
  WebContents* preview_dialog = web_ui()->GetWebContents();
  BackgroundPrintingManager* background_printing_manager =
      g_browser_process->background_printing_manager();
  if (background_printing_manager->HasPrintPreviewDialog(preview_dialog)) {
    // Dialog is hidden but is still generating the preview. Cancel the print
    // request as it can't be completed.
    background_printing_manager->OnPrintRequestCancelled(preview_dialog);
    handler_->OnPrintRequestCancelled();
  } else {
    // Initiator was closed while print preview dialog was still open.
    OnClosePrintPreviewDialog();
  }
}

void PrintPreviewUI::OnPrintPreviewRequest(int request_id) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);

  if (!initial_preview_start_time_.is_null()) {
    base::UmaHistogramTimes(
        "PrintPreview.InitializationTime",
        base::TimeTicks::Now() - initial_preview_start_time_);
  }
  GetPrintPreviewRequestIdMap()[id_] = request_id;
}

void PrintPreviewUI::DidStartPreview(mojom::DidStartPreviewParamsPtr params,
                                     int32_t request_id) {
  if (params->page_count == 0 || params->page_count > kMaxPageCount ||
      params->pages_to_render.empty()) {
    receiver_.ReportBadMessage(kInvalidArgsForDidStartPreview);
    return;
  }

  for (uint32_t page_index : params->pages_to_render) {
    if (!IsValidPageIndex(page_index, params->page_count)) {
      receiver_.ReportBadMessage(kInvalidArgsForDidStartPreview);
      return;
    }
  }

  if (!printing::NupParameters::IsSupported(params->pages_per_sheet)) {
    receiver_.ReportBadMessage(kInvalidArgsForDidStartPreview);
    return;
  }

  if (params->page_size.IsEmpty()) {
    receiver_.ReportBadMessage(kInvalidArgsForDidStartPreview);
    return;
  }

  pages_to_render_ = params->pages_to_render;
  pages_to_render_index_ = 0;
  pages_per_sheet_ = params->pages_per_sheet;
  page_size_ = ToFlooredSize(params->page_size);
  ClearAllPreviewData();

  if (g_test_delegate) {
    g_test_delegate->DidGetPreviewPageCount(params->page_count);
  }
  handler_->SendPageCountReady(base::checked_cast<int>(params->page_count),
                               params->fit_to_page_scaling, request_id);
}

void PrintPreviewUI::DidGetDefaultPageLayout(
    mojom::PageSizeMarginsPtr page_layout_in_points,
    const gfx::RectF& printable_area_in_points,
    bool all_pages_have_custom_size,
    bool all_pages_have_custom_orientation,
    int32_t request_id) {
  if (printable_area_in_points.width() <= 0 ||
      printable_area_in_points.height() <= 0) {
    NOTREACHED();
  }
  // Save printable_area_in_points information for N-up conversion.
  printable_area_ = ToEnclosedRect(printable_area_in_points);

  if (page_layout_in_points->content_width < 0 ||
      page_layout_in_points->content_height < 0) {
    // Even though it early returns here, it doesn't block printing the page.
    return;
  }

  base::DictValue layout;
  layout.Set(kSettingMarginTop, page_layout_in_points->margin_top);
  layout.Set(kSettingMarginLeft, page_layout_in_points->margin_left);
  layout.Set(kSettingMarginBottom, page_layout_in_points->margin_bottom);
  layout.Set(kSettingMarginRight, page_layout_in_points->margin_right);
  layout.Set(kSettingContentWidth, page_layout_in_points->content_width);
  layout.Set(kSettingContentHeight, page_layout_in_points->content_height);
  layout.Set(kSettingPrintableAreaX, printable_area_in_points.x());
  layout.Set(kSettingPrintableAreaY, printable_area_in_points.y());
  layout.Set(kSettingPrintableAreaWidth, printable_area_in_points.width());
  layout.Set(kSettingPrintableAreaHeight, printable_area_in_points.height());
  handler_->SendPageLayoutReady(std::move(layout), all_pages_have_custom_size,
                                all_pages_have_custom_orientation, request_id);
}

bool PrintPreviewUI::OnPendingPreviewPage(uint32_t page_index) {
  if (pages_to_render_index_ >= pages_to_render_.size()) {
    return false;
  }

  bool matched = page_index == pages_to_render_[pages_to_render_index_];
  ++pages_to_render_index_;
  return matched;
}

void PrintPreviewUI::OnCancelPendingPreviewRequest() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);

  if (!id_.is_empty()) {
    GetPrintPreviewRequestIdMap()[id_] = -1;
  }
}

void PrintPreviewUI::OnPrintPreviewFailed(int request_id) {
  OnCancelPendingPreviewRequest();
  if (g_test_delegate) {
    g_test_delegate->PreviewFailed();
  }
  handler_->OnPrintPreviewFailed(request_id);
}

void PrintPreviewUI::OnHidePreviewDialog() {
  WebContents* preview_dialog = web_ui()->GetWebContents();
  BackgroundPrintingManager* background_printing_manager =
      g_browser_process->background_printing_manager();
  if (background_printing_manager->HasPrintPreviewDialog(preview_dialog)) {
    return;
  }

  ConstrainedWebDialogDelegate* delegate = GetConstrainedDelegate();
  if (!delegate) {
    return;
  }
  std::unique_ptr<content::WebContents> preview_contents =
      delegate->ReleaseWebContents();
  CHECK_EQ(preview_dialog, preview_contents.get(), base::NotFatalUntil::M162);
  background_printing_manager->OwnPrintPreviewDialog(
      std::move(preview_contents));
  OnClosePrintPreviewDialog();
}

void PrintPreviewUI::OnClosePrintPreviewDialog() {
  if (dialog_closed_) {
    return;
  }
  dialog_closed_ = true;
  ConstrainedWebDialogDelegate* delegate = GetConstrainedDelegate();
  if (!delegate) {
    return;
  }
  delegate->GetWebDialogDelegate()->OnDialogClosed(std::string());
  delegate->OnDialogCloseFromWebUI();
}

void PrintPreviewUI::MaybeStartCujSession(WebContents* initiator) {
  if (!cuj_tracker_) {
    cuj_tracker_ = CujTracker::CreateAndMaybeEmitEvent(initiator);
  }
}

void PrintPreviewUI::RecordCujOutcome(CujOutcome outcome) {
  if (cuj_tracker_) {
    cuj_tracker_->RecordOutcome(outcome);
  }
}

void PrintPreviewUI::SetOptionsFromDocument(
    const mojom::OptionsFromDocumentParamsPtr params,
    int32_t request_id) {
  if (ShouldCancelRequest(id_, request_id)) {
    return;
  }
  handler_->SendPrintPresetOptions(params->is_scaling_disabled, params->copies,
                                   params->duplex, request_id);
}

void PrintPreviewUI::DidPrepareDocumentForPreview(int32_t document_cookie,
                                                  int32_t request_id) {
  // Determine if document composition from individual pages with the print
  // compositor is the desired configuration. Issue a preparation call to the
  // PrintCompositeClient if that hasn't been done yet. Otherwise, return early.
  if (!ShouldUseCompositor()) {
    return;
  }

  WebContents* web_contents = GetInitiator(web_ui());
  if (!web_contents) {
    return;
  }

  // For case of print preview, page metafile is used to composite into
  // the document PDF at same time.  Need to indicate that this scenario
  // is at play for the compositor.
  auto* client = PrintCompositeClient::FromWebContents(web_contents);
  CHECK(client, base::NotFatalUntil::M162);
  if (client->GetIsDocumentConcurrentlyComposited(document_cookie)) {
    return;
  }

  content::RenderFrameHost* render_frame_host =
      PrintViewManager::FromWebContents(web_contents)->print_preview_rfh();
  // |render_frame_host| could be null when the print preview dialog is closed.
  if (!render_frame_host) {
    return;
  }

  PRINTER_LOG(EVENT) << "Compositing for PDF document type";
  client->PrepareToCompositeDocument(
      document_cookie, *render_frame_host,
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(
          base::BindOnce(&PrintPreviewUI::OnPrepareForDocumentToPdfDone,
                         weak_ptr_factory_.GetWeakPtr(), request_id),
          mojom::PrintCompositor::Status::kCompositingFailure));
}

void PrintPreviewUI::DidPreviewPage(mojom::DidPreviewPageParamsPtr params,
                                    int32_t request_id) {
  uint32_t page_index = params->page_index;
  const mojom::DidPrintContentParams& content = *params->content;
  if (page_index == kInvalidPageIndex ||
      !content.metafile_data_region.IsValid()) {
    return;
  }

  if (!OnPendingPreviewPage(page_index)) {
    receiver_.ReportBadMessage(kInvalidPageIndexForDidPreviewPage);
    return;
  }

  if (ShouldUseCompositor()) {
    // Don't bother compositing if this request has been cancelled already.
    if (ShouldCancelRequest(id_, request_id)) {
      return;
    }

    WebContents* web_contents = GetInitiator(web_ui());
    if (!web_contents) {
      return;
    }

    auto* client = PrintCompositeClient::FromWebContents(web_contents);
    CHECK(client, base::NotFatalUntil::M162);

    content::RenderFrameHost* render_frame_host =
        PrintViewManager::FromWebContents(web_contents)->print_preview_rfh();
    // |render_frame_host| could be null when the print preview dialog is
    // closed.
    if (!render_frame_host) {
      return;
    }

    // Use utility process to convert Skia metafile to PDF.
    client->CompositePage(
        params->document_cookie, render_frame_host, content,
        mojo::WrapCallbackWithDefaultInvokeIfNotRun(
            base::BindOnce(&PrintPreviewUI::OnCompositePdfPageDone,
                           weak_ptr_factory_.GetWeakPtr(), page_index,
                           params->document_cookie, request_id),
            mojom::PrintCompositor::Status::kCompositingFailure,
            base::ReadOnlySharedMemoryRegion()));
  } else {
    NotifyUIPreviewPageReady(
        page_index, request_id,
        base::RefCountedSharedMemoryMapping::CreateFromWholeRegion(
            content.metafile_data_region));
  }
}

void PrintPreviewUI::MetafileReadyForPrinting(
    mojom::DidPreviewDocumentParamsPtr params,
    int32_t request_id) {
  // Always try to stop the worker.
  StopWorker(params->document_cookie);

  const bool use_compositor = ShouldUseCompositor();
  const bool is_modifiable = IsSourceModifiable(web_ui());
  const base::ReadOnlySharedMemoryRegion& metafile =
      params->content->metafile_data_region;

  // Validate that the metafile state matches expectations.
  if (!IsValidMetafile(use_compositor, is_modifiable, metafile.IsValid())) {
    return;
  }

  if (params->expected_pages_count == 0) {
    receiver_.ReportBadMessage(kInvalidPageCountForMetafileReadyForPrinting);
    return;
  }

  if (use_compositor) {
    // Don't bother compositing if this request has been cancelled already.
    if (ShouldCancelRequest(id_, request_id)) {
      return;
    }

    auto callback = base::BindOnce(&PrintPreviewUI::OnCompositeToPdfDone,
                                   weak_ptr_factory_.GetWeakPtr(),
                                   params->document_cookie, request_id);

    WebContents* web_contents = GetInitiator(web_ui());
    if (!web_contents) {
      return;
    }

    auto* client = PrintCompositeClient::FromWebContents(web_contents);
    auto wrapped_callback = mojo::WrapCallbackWithDefaultInvokeIfNotRun(
        std::move(callback),
        mojom::PrintCompositor::Status::kCompositingFailure,
        base::ReadOnlySharedMemoryRegion());

    if (is_modifiable) {
      // Page metafile is used to composite into the document at same time.
      // Need to provide particulars of how many pages are required before
      // document will be completed.
      client->FinishDocumentComposition(params->document_cookie,
                                        params->expected_pages_count,
                                        std::move(wrapped_callback));
    } else {
      content::RenderFrameHost* render_frame_host =
          PrintViewManager::FromWebContents(web_contents)->print_preview_rfh();
      if (!render_frame_host) {
        return;
      }
      if (!LooksLikePdf(
              metafile.MapAt(0, std::min<size_t>(1024, metafile.GetSize()))
                  .GetMemoryAsSpan<const uint8_t>())) {
        return;
      }
      client->CompositeDocument(
          params->document_cookie, *render_frame_host, *params->content,
          /*is_pdf=*/true, ui::AXTreeUpdate(),
          mojom::GenerateDocumentOutline::kNone, std::move(wrapped_callback));
    }
  } else {
    NotifyUIPreviewDocumentReady(
        request_id,
        base::RefCountedSharedMemoryMapping::CreateFromWholeRegion(metafile));
  }
}

void PrintPreviewUI::PrintPreviewFailed(int32_t document_cookie,
                                        int32_t request_id) {
  StopWorker(document_cookie);
  if (ShouldCancelRequest(id_, request_id)) {
    return;
  }
  OnPrintPreviewFailed(request_id);
}

void PrintPreviewUI::PrintPreviewCancelled(int32_t document_cookie,
                                           int32_t request_id) {
  // Always need to stop the worker.
  StopWorker(document_cookie);
  if (ShouldCancelRequest(id_, request_id)) {
    return;
  }
  handler_->OnPrintPreviewCancelled(request_id);
}

void PrintPreviewUI::PrinterSettingsInvalid(int32_t document_cookie,
                                            int32_t request_id) {
  StopWorker(document_cookie);
  if (ShouldCancelRequest(id_, request_id)) {
    return;
  }
  handler_->OnInvalidPrinterSettings(request_id);
}

// static
void PrintPreviewUI::SetDelegateForTesting(TestDelegate* delegate) {
  g_test_delegate = delegate;
}

void PrintPreviewUI::SetSelectedFileForTesting(const base::FilePath& path) {
  handler_->FileSelectedForTesting(path, 0);  // IN-TEST
}

void PrintPreviewUI::SetPdfSavedClosureForTesting(base::OnceClosure closure) {
  handler_->SetPdfSavedClosureForTesting(std::move(closure));
}

void PrintPreviewUI::SetPrintPreviewDataForIndexForTest(
    int index,
    scoped_refptr<base::RefCountedMemory> data) {
  SetPrintPreviewDataForIndex(index, data);
}

void PrintPreviewUI::ClearAllPreviewDataForTest() {
  ClearAllPreviewData();
}

void PrintPreviewUI::SetPreviewUIId() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  CHECK(id_.is_empty(), base::NotFatalUntil::M162);

  id_ = base::UnguessableToken::Create();
  GetPrintPreviewRequestIdMap()[id_] = -1;
}

}  // namespace printing
