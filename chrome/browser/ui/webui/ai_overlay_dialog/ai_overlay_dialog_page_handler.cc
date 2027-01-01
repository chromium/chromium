// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/ai_overlay_dialog/ai_overlay_dialog_page_handler.h"

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/check.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "build/android_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/ui/ai_overlay_dialog/ai_overlay_dialog_controller.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/webui/ai_overlay_dialog/ai_overlay_dialog_untrusted_ui.h"
#include "chrome/browser/ui/webui/ai_overlay_dialog/page_context_monitor.h"
#include "chrome/browser/ui/webui/ai_overlay_dialog/tools/generated_tool_definitions.h"
#include "chrome/browser/ui/webui/ai_overlay_dialog/tools/tools.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/actor/actor_constants.h"
#include "chrome/common/chrome_render_frame.mojom.h"
#include "chrome/common/chrome_switches.h"
#include "components/actor/core/tool_declaration.h"
#include "components/optimization_guide/content/browser/page_content_image_extractor.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/content/browser/page_content_proto_util.h"
#include "components/tabs/public/tab_interface.h"
#include "components/ttc/app/public/page_context_types.h"
#include "components/ttc/app/public/tool_types.h"
#include "components/vector_icons/vector_icons.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/message.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/common/dom/dom_node_id.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom-shared.h"
#include "ui/gfx/codec/jpeg_codec.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/tab_list/tab_list_interface.h"
#endif

#if BUILDFLAG(IS_DESKTOP_ANDROID)
#include "chrome/browser/ui/android/ai_overlay_dialog/ai_overlay_dialog_bridge.h"
#else
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/vector_icons/vector_icons.h"
#include "ui/actions/actions.h"
#include "ui/base/models/image_model.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/image/canvas_image_source.h"
#include "ui/gfx/paint_vector_icon.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/menus/simple_menu_model.h"
#endif

namespace {

content::WebContents* GetActiveWebContentsFromBrowser(
    BrowserWindowInterface* browser) {
#if !BUILDFLAG(IS_ANDROID)
  return browser ? browser->GetTabStripModel()->GetActiveWebContents()
                 : nullptr;
#else
  if (!browser) {
    return nullptr;
  }

  TabListInterface* tab_list = TabListInterface::From(browser);
  tabs::TabInterface* tab = tab_list ? tab_list->GetActiveTab() : nullptr;
  return tab ? tab->GetContents() : nullptr;
#endif
}

#if !BUILDFLAG(IS_ANDROID)
class AnimatedIconSource : public gfx::CanvasImageSource {
 public:
  static constexpr int kIconSize = ui::SimpleMenuModel::kDefaultIconSize;  // 16
  static constexpr int kCanvasSize = 22;

  AnimatedIconSource(const gfx::VectorIcon* icon, float energy, SkColor color)
      : CanvasImageSource(gfx::Size(kCanvasSize, kCanvasSize)),
        icon_(icon),
        energy_(energy),
        color_(color) {}

  void Draw(gfx::Canvas* canvas) override {
    // 1. Draw the vector icon in the center of our expanded canvas
    int offset = (kCanvasSize - kIconSize) / 2;
    canvas->Save();
    canvas->Translate(gfx::Vector2d(offset, offset));
    gfx::PaintVectorIcon(canvas, *icon_, kIconSize, color_);
    canvas->Restore();

    // 2. Draw the animated circle if energy is present
    if (energy_ > 0.01f) {
      // Scale from 1.0 to 1.4 of the *icon's* original bounds
      float radius_fraction = 1.0f + (0.4f * energy_);
      float base_radius = kIconSize / 2.0f;
      float radius = base_radius * radius_fraction;

      cc::PaintFlags flags;
      flags.setAntiAlias(true);
      flags.setStyle(cc::PaintFlags::kStroke_Style);
      flags.setStrokeWidth(1.5f);
      flags.setColor(SK_ColorWHITE);

      // Draw relative to the expanded canvas center
      gfx::PointF center(kCanvasSize / 2.0f, kCanvasSize / 2.0f);
      canvas->DrawCircle(center, radius, flags);
    }
  }

 private:
  raw_ptr<const gfx::VectorIcon> icon_;
  float energy_;
  SkColor color_;
};
#endif

// Builds a failed ToolResponse from an AiOverlayTools error string.
ttc::ToolResponse ToolFailure(std::string message) {
  return ttc::ToolResponse::Error(message.empty()
                                      ? std::string("Tool execution failed")
                                      : std::move(message));
}

}  // namespace

namespace ttc {

AiOverlayDialogPageHandler::AiOverlayDialogPageHandler(
    mojo::PendingReceiver<ai_overlay_dialog::mojom::PageHandler> receiver,
    mojo::PendingRemote<ai_overlay_dialog::mojom::Page> remote,
    BrowserWindowInterface* browser,
    AiOverlayDialogUntrustedUI* untrusted_ui)
    : receiver_(this, std::move(receiver)),
      page_(std::move(remote)),
      browser_(browser),
      untrusted_ui_(untrusted_ui) {
  if (auto* controller = AiOverlayDialogController::From(browser_)) {
    controller->AddObserver(this);
    page_->SetInputCaptionsVisible(controller->input_captions_visible());
    page_->SetOutputCaptionsVisible(controller->output_captions_visible());
    page_->SetUsePersona(controller->use_persona());
  }
}

AiOverlayDialogPageHandler::~AiOverlayDialogPageHandler() {
  if (auto* controller = AiOverlayDialogController::From(browser_)) {
    controller->RemoveObserver(this);
  }
}

void AiOverlayDialogPageHandler::GetMockAudioData(
    GetMockAudioDataCallback callback) {
  std::string path_string = features::kAiOverlayDialogMockJsonPath.Get();
  std::replace(path_string.begin(), path_string.end(), '+', '/');
  if (path_string.empty()) {
    VLOG(1) << "MockAudioData path not specified";
    std::move(callback).Run(std::nullopt);
    return;
  }

  VLOG(1) << "Using MockAudioData from: " << path_string;

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(
          [](const std::string& path_string) -> std::optional<std::string> {
            std::string data;
            if (!base::ReadFileToString(
                    base::FilePath::FromUTF8Unsafe(path_string), &data)) {
              return std::nullopt;
            }

            VLOG(1) << "\tMockAudioData head: " << data.substr(0, 100);
            return data;
          },
          path_string),
      std::move(callback));
}

void AiOverlayDialogPageHandler::UpdateAudioEnergy(float energy) {
#if BUILDFLAG(IS_DESKTOP_ANDROID)
  ttc::UpdateAudioEnergyJni(browser_, energy);
#else
  if (!overlay_action_item_) {
    overlay_action_item_ = actions::ActionManager::Get().FindAction(
        kActionShowAiOverlayDialog,
        BrowserActions::From(browser_)->root_action_item());
  }

  if (overlay_action_item_) {
    auto* controller = AiOverlayDialogController::From(browser_);
    const gfx::VectorIcon* base_icon =
        (controller && controller->IsOverlayShowing())
            ? &(features::IsRoundedIconsEnabled()
                    ? vector_icons::kPauseFilledIcon
                    : vector_icons::kPauseOldIcon)
            : &(features::IsRoundedIconsEnabled() ? vector_icons::kMicFilledIcon
                                                  : vector_icons::kMicOldIcon);

    overlay_action_item_->SetImage(ui::ImageModel::FromImageGenerator(
        base::BindRepeating(
            [](const gfx::VectorIcon* icon, float current_energy,
               const ui::ColorProvider* color_provider) -> gfx::ImageSkia {
              SkColor icon_color = color_provider->GetColor(ui::kColorIcon);
              return gfx::CanvasImageSource::MakeImageSkia<AnimatedIconSource>(
                  icon, current_energy, icon_color);
            },
            base_icon, energy),
        gfx::Size(AnimatedIconSource::kCanvasSize,
                  AnimatedIconSource::kCanvasSize)));
  }
#endif
}

void AiOverlayDialogPageHandler::Close() {
  if (auto* controller = AiOverlayDialogController::From(browser_)) {
    // CloseOverlay() turns off listening and closes the overlay WebUI dialog
    // interface.
    controller->CloseOverlay();
  }
}

void AiOverlayDialogPageHandler::DidChangePage(
    const GURL& url,
    const std::optional<std::u16string>& title,
    const std::optional<std::string>& content) {
  VLOG(1) << "Did Change Page";
  VLOG(1) << "\tURL: " << url.spec();
  if (title.has_value()) {
    VLOG(1) << "\tTitle: " << base::UTF16ToUTF8(title.value());
  }
  if (content.has_value()) {
    VLOG(1) << "\tContent: " << content.value().substr(0, 200) << "...";
  }

  page_->DidChangePage(
      url.spec(),
      title.has_value() ? std::make_optional(base::UTF16ToUTF8(title.value()))
                        : std::nullopt,
      content);

  if (ttc_mes_client_ && ttc_mes_client_->is_transport_connected()) {
    PageContextMonitor* pcm =
        untrusted_ui_ ? untrusted_ui_->page_context_monitor() : nullptr;
    if (pcm && pcm->last_page_content().has_value()) {
      ttc_mes_client_->SendContextUpdate(SharedPageContext(
          TabContextInfo(
              url, title.has_value() ? base::UTF16ToUTF8(title.value()) : "",
              /*mime_type=*/std::string()),
          *pcm->last_page_content()));
    }
  }
}

void AiOverlayDialogPageHandler::UpdateCurrentPageContext(
    const std::u16string& title,
    ai_overlay_dialog::mojom::PageContentNodePtr root_node,
    std::vector<ai_overlay_dialog::mojom::WebMcpToolDefinitionPtr>
        webmcp_tools) {
  VLOG(1) << "Update Current Page Context";
  VLOG(1) << "\tTitle: " << base::UTF16ToUTF8(title);

  page_->UpdateCurrentPageContext(
      base::UTF16ToUTF8(title), std::move(root_node), std::move(webmcp_tools));
}

void AiOverlayDialogPageHandler::OnInputCaptionsVisibleChanged(bool visible) {
  page_->SetInputCaptionsVisible(visible);
}

void AiOverlayDialogPageHandler::OnOutputCaptionsVisibleChanged(bool visible) {
  page_->SetOutputCaptionsVisible(visible);
}

void AiOverlayDialogPageHandler::OnUsePersonaChanged(bool use_persona) {
  page_->SetUsePersona(use_persona);
}

void AiOverlayDialogPageHandler::GetCursorPosition(
    GetCursorPositionCallback callback) {
  PageContextMonitor* monitor =
      untrusted_ui_ ? untrusted_ui_->page_context_monitor() : nullptr;
  if (!monitor) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  std::move(callback).Run(monitor->GetCursorPosition());
}

void AiOverlayDialogPageHandler::CaptureRawViewportRegion(
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height,
    CaptureRawViewportRegionCallback callback) {
  content::WebContents* web_contents =
      GetActiveWebContentsFromBrowser(browser_);

  if (!web_contents) {
    std::move(callback).Run(nullptr);
    return;
  }

  content::RenderWidgetHostView* view = web_contents->GetRenderWidgetHostView();
  if (!view) {
    std::move(callback).Run(nullptr);
    return;
  }

  gfx::Rect crop_rect_logical =
      gfx::IntersectRects(gfx::Rect(web_contents->GetContainerBounds().size()),
                          gfx::Rect(x, y, width, height));

  float scale = view->GetDeviceScaleFactor();

  view->CopyFromSurface(
      crop_rect_logical, gfx::Size(), base::TimeDelta(),
      base::BindOnce(
          [](float scale, CaptureRawViewportRegionCallback cb,
             const content::CopyFromSurfaceResult& result) {
            if (!result.has_value() || result->bitmap.drawsNothing()) {
              std::move(cb).Run(nullptr);
              return;
            }

            const SkBitmap& bitmap = result->bitmap;
            std::optional<std::vector<uint8_t>> jpeg_bytes =
                gfx::JPEGCodec::Encode(bitmap.pixmap(), 85);
            if (!jpeg_bytes.has_value()) {
              std::move(cb).Run(nullptr);
              return;
            }

            auto res = ai_overlay_dialog::mojom::RawViewportRegionResult::New();
            res->jpeg_bytes =
                mojo_base::BigBuffer(base::as_byte_span(*jpeg_bytes));
            res->width = bitmap.width();
            res->height = bitmap.height();
            res->scale_factor = scale;
            std::move(cb).Run(std::move(res));
          },
          scale, std::move(callback)));
}

void AiOverlayDialogPageHandler::SetRememberedNote(
    ai_overlay_dialog::mojom::RememberedNotePtr note,
    SetRememberedNoteCallback callback) {
  if (!note || note->key.empty()) {
    std::move(callback).Run(false);
    return;
  }
  auto* controller = AiOverlayDialogController::From(browser_);
  if (!controller) {
    std::move(callback).Run(false);
    return;
  }
  controller->SetRememberedNote(note->key, note->value);
  std::move(callback).Run(true);
}

void AiOverlayDialogPageHandler::GetRememberedNotes(
    GetRememberedNotesCallback callback) {
  auto* controller = AiOverlayDialogController::From(browser_);
  if (!controller) {
    std::move(callback).Run({});
    return;
  }

  std::vector<ai_overlay_dialog::mojom::RememberedNotePtr> result;
  auto notes = controller->GetRememberedNotes();
  result.reserve(notes.size());
  for (const auto& [key, value] : notes) {
    auto note = ai_overlay_dialog::mojom::RememberedNote::New();
    note->key = key;
    note->value = value;
    result.push_back(std::move(note));
  }
  std::move(callback).Run(std::move(result));
}

void AiOverlayDialogPageHandler::GetImageBytes(
    const blink::DOMNodeIdType& dom_node_id,
    GetImageBytesCallback callback) {
  content::WebContents* contents = GetActiveWebContentsFromBrowser(browser_);
  if (!contents || !contents->GetPrimaryMainFrame()) {
    std::move(callback).Run(nullptr);
    return;
  }

  std::optional<std::string> document_identifier =
      optimization_guide::DocumentIdentifierUserData::GetDocumentIdentifier(
          contents->GetPrimaryMainFrame()->GetGlobalFrameToken());
  if (!document_identifier.has_value()) {
    std::move(callback).Run(nullptr);
    return;
  }

  PageContextMonitor* page_context_monitor =
      untrusted_ui_ ? untrusted_ui_->page_context_monitor() : nullptr;
  if (!page_context_monitor) {
    std::move(callback).Run(nullptr);
    return;
  }

  std::optional<int32_t> resolved_id =
      page_context_monitor->ResolveImageDomNodeId(*document_identifier,
                                                  dom_node_id.value());
  if (!resolved_id.has_value()) {
    std::move(callback).Run(nullptr);
    return;
  }

  optimization_guide::GetImageBytes(
      contents, *document_identifier, *resolved_id,
      base::BindOnce(
          [](GetImageBytesCallback cb,
             blink::mojom::AIPageContentImageBytesResultPtr result) {
            if (!result || result->image_bytes.size() == 0 ||
                !result->image_info ||
                !result->image_info->mime_type.has_value() ||
                result->image_info->mime_type->empty()) {
              std::move(cb).Run(nullptr);
              return;
            }
            auto out_result = ai_overlay_dialog::mojom::ImageBytesResult::New();
            out_result->image_bytes = std::move(result->image_bytes);
            out_result->mime_type = *result->image_info->mime_type;
            std::move(cb).Run(std::move(out_result));
          },
          std::move(callback)));
}

void AiOverlayDialogPageHandler::ExecuteWebMcpTool(
    const std::string& tool_name,
    ::base::Value args,
    ExecuteWebMcpToolCallback callback) {
  if (!features::kAiOverlayDialogPageTools.Get()) {
    std::move(callback).Run(base::unexpected("Page tools are not enabled."));
    return;
  }

  content::WebContents* web_contents =
      GetActiveWebContentsFromBrowser(browser_);
  if (!web_contents || !web_contents->GetPrimaryMainFrame()) {
    std::move(callback).Run(base::unexpected("No active browser tab."));
    return;
  }

  content::RenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();

  PageContextMonitor* page_context_monitor =
      untrusted_ui_ ? untrusted_ui_->page_context_monitor() : nullptr;

  // 1. TOCTOU Check: Verify the primary main frame's DocumentIdentifier still
  // matches the document snapshot from which PageContextMonitor extracted the
  // tools.
  auto current_doc_id = optimization_guide::DocumentIdentifierUserData::
                            GetOrCreateForCurrentDocument(rfh)
                                ->token();
  if (!page_context_monitor ||
      current_doc_id != page_context_monitor->active_document_id()) {
    std::move(callback).Run(base::unexpected(
        "The active page changed or navigated away since the tool was "
        "discovered."));
    return;
  }

  // 2. Verify tool exists on the current document and check consequential
  // annotation.
  const CachedWebMcpTool* tool_meta =
      page_context_monitor->GetWebMcpTool(tool_name);
  if (!tool_meta) {
    std::move(callback).Run(base::unexpected(
        "Unknown WebMCP tool on active document: " + tool_name));
    return;
  }

  if (tool_meta->consequential) {
    // TODO(gklassen): Require verbal confirmation from the user before
    // executing consequential (state-mutating) WebMCP tools once verbal
    // confirmation is implemented.
    DVLOG(1)
        << "Executing consequential WebMCP tool without verbal confirmation: "
        << tool_name;
  }

  // 3. Construct ToolInvocation and invoke directly on ChromeRenderFrame.
  std::string arguments_json;
  if (args.is_string()) {
    arguments_json = args.GetString();
  } else if (!base::JSONWriter::Write(args, &arguments_json)) {
    arguments_json = "{}";
  }

  auto invocation = actor::mojom::ToolInvocation::New();
  invocation->task_id = actor::TaskId();
  invocation->execution_id = blink::ToolInvocationToken();
  auto script_action = actor::mojom::ScriptToolAction::New();
  script_action->name = tool_name;
  script_action->input_arguments = std::move(arguments_json);
  invocation->action =
      actor::mojom::ToolAction::NewScriptTool(std::move(script_action));
  invocation->target =
      actor::mojom::ToolTarget::NewDomNodeId(actor::kRootElementDomNodeId);

  // Provide transient user activation to the frame so WebMCP navigations are
  // permitted.
  rfh->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kActorWebMCP);

  mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame> render_frame;
  rfh->GetRemoteAssociatedInterfaces()->GetInterface(&render_frame);
  auto* raw_render_frame = render_frame.get();

  raw_render_frame->InvokeTool(
      std::move(invocation),
      base::BindOnce(&AiOverlayDialogPageHandler::OnWebMcpToolInvoked,
                     weak_factory_.GetWeakPtr(), std::move(render_frame),
                     std::move(callback)));
}

void AiOverlayDialogPageHandler::OnWebMcpToolInvoked(
    mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame> /*keep_alive*/,
    ExecuteWebMcpToolCallback callback,
    actor::mojom::ActionResultPtr result) {
  constexpr size_t kMaxWebMcpResultBytes = 16 * 1024;  // 16 KB cap

  if (!result || !result->script_tool_response ||
      !result->script_tool_response->result.has_value()) {
    std::move(callback).Run(base::unexpected(
        "WebMCP tool execution failed or returned no result."));
    return;
  }

  std::string output = result->script_tool_response->result.value();
  if (output.size() > kMaxWebMcpResultBytes) {
    output.resize(kMaxWebMcpResultBytes);
  }

  std::optional<base::Value> parsed =
      base::JSONReader::Read(output, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  if (parsed.has_value()) {
    std::move(callback).Run(base::ok(std::move(*parsed)));
  } else {
    std::move(callback).Run(base::ok(base::Value(std::move(output))));
  }
}

void AiOverlayDialogPageHandler::StartStreamingSession() {
  if (!features::kAiOverlayDialogUseMes.Get()) {
    VLOG(1) << "StartStreamingSession called but use_mes is disabled";
    return;
  }
  if (!ttc_mes_client_) {
    ttc_mes_client_ = std::make_unique<TtcMesClient>(
        OptimizationGuideKeyedServiceFactory::GetForProfile(
            browser_->GetProfile()));
  }
  ttc_mes_client_->Connect(this, {});
  SendToolSetUpdate();
}

void AiOverlayDialogPageHandler::SendToolSetUpdate() {
  if (!ttc_mes_client_) {
    return;
  }

  std::vector<ToolDefinition> tools;
  std::optional<base::ListValue> root = base::JSONReader::ReadList(
      kBuiltInToolDefinitionsJson, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  if (root && !root->empty()) {
    const base::DictValue* container = (*root)[0].GetIfDict();
    const base::ListValue* decls =
        container ? container->FindList("functionDeclarations") : nullptr;
    if (decls) {
      for (const auto& item : *decls) {
        const base::DictValue* decl = item.GetIfDict();
        if (!decl) {
          continue;
        }
        const std::string* name = decl->FindString("name");
        const std::string* desc = decl->FindString("description");
        if (!name || !desc) {
          continue;
        }

        const base::DictValue* params = decl->FindDict("parameters");
        base::DictValue params_schema =
            params ? params->Clone() : base::DictValue();

        const std::string* behavior_str = decl->FindString("behavior");
        const ToolDefinition::Behavior behavior =
            (behavior_str && *behavior_str == "NON_BLOCKING")
                ? ToolDefinition::Behavior::kNonBlocking
                : ToolDefinition::Behavior::kBlocking;

        const ToolDefinition::Verbalization verbalization =
            (*name == "open_url" || *name == "switch_tab" ||
             *name == "close_current_tab" || *name == "go_back" ||
             *name == "go_forward" || *name == "reload_page" ||
             *name == "scroll" || *name == "play_video" ||
             *name == "pause_video" || *name == "click_element" ||
             *name == "set_text" || *name == "select_option")
                ? ToolDefinition::Verbalization::kSilentAction
                : ToolDefinition::Verbalization::kStandard;

        tools.emplace_back(
            actor::ToolDeclaration(*name, *desc, std::move(params_schema), {}),
            behavior, verbalization);
      }
    }
  }

  // Add extra built-in action tools.
  actor::ToolDeclaration close_voice_interface(
      "close_voice_interface",
      "Close voice interface and stop listening/speaking.", base::DictValue(),
      {});
  tools.emplace_back(std::move(close_voice_interface),
                     ToolDefinition::Behavior::kNonBlocking,
                     ToolDefinition::Verbalization::kSilentAction);

  std::optional<base::DictValue> rem_params = base::JSONReader::ReadDict(
      R"({"type":"OBJECT","properties":{"key":{"type":"STRING"},)"
      R"("value":{"type":"STRING"}},"required":["key","value"]})",
      base::JSON_PARSE_RFC);
  CHECK(rem_params);
  actor::ToolDeclaration remember_this(
      "remember_this",
      "Save a conversational fact or note to remember for later. "
      "Use this tool when the user asks you to remember something for "
      "later.",
      std::move(*rem_params), {});
  tools.emplace_back(std::move(remember_this),
                     ToolDefinition::Behavior::kBlocking,
                     ToolDefinition::Verbalization::kStandard);

  std::optional<base::DictValue> forget_params = base::JSONReader::ReadDict(
      R"({"type":"OBJECT","properties":{"key":{"type":"STRING"}},)"
      R"("required":["key"]})",
      base::JSON_PARSE_RFC);
  CHECK(forget_params);
  actor::ToolDeclaration forget_this(
      "forget_this", "Delete a remembered conversational fact or note.",
      std::move(*forget_params), {});
  tools.emplace_back(std::move(forget_this),
                     ToolDefinition::Behavior::kBlocking,
                     ToolDefinition::Verbalization::kStandard);

  VLOG(1) << "Sending ToolSetUpdate with " << tools.size() << " active tools";
  ttc_mes_client_->SendToolSetUpdate(tools);
}

void AiOverlayDialogPageHandler::SendAudioChunk(mojo_base::BigBuffer pcm_data) {
  if (ttc_mes_client_ && ttc_mes_client_->is_transport_connected()) {
    // The renderer sends signed PCM16 samples packed as little-endian bytes.
    // The buffer length is renderer-controlled, so validate it holds a whole
    // number of samples before reinterpreting; reinterpret_span() would
    // otherwise CHECK-fail on a compromised renderer's input.
    base::span<const uint8_t> bytes = base::span(pcm_data);
    if (bytes.size() % sizeof(int16_t) != 0) {
      mojo::ReportBadMessage("Audio chunk is not a whole number of samples");
      return;
    }
    ttc_mes_client_->SendAudioChunk(
        base::subtle::reinterpret_span<const int16_t>(bytes));
  }
}

void AiOverlayDialogPageHandler::SendTextInput(const std::string& text) {
  if (ttc_mes_client_ && ttc_mes_client_->is_transport_connected()) {
    ttc_mes_client_->SendTextInput(text);
  }
}

void AiOverlayDialogPageHandler::ReportPlaybackStatus(
    int64_t last_played_sequence_number) {}

void AiOverlayDialogPageHandler::StopStreamingSession() {
  if (ttc_mes_client_) {
    ttc_mes_client_->Close();
  }
}

void AiOverlayDialogPageHandler::OnBackendInitialized() {
  if (page_.is_bound()) {
    page_->OnStreamingSessionStateChanged(/*connected=*/true,
                                          /*session_id=*/"",
                                          /*error_message=*/"");
  }
}

void AiOverlayDialogPageHandler::OnBackendClosed() {
  if (page_.is_bound()) {
    page_->OnStreamingSessionStateChanged(/*connected=*/false,
                                          /*session_id=*/"",
                                          /*error_message=*/"");
  }
}

void AiOverlayDialogPageHandler::OnBackendError(ErrorCode error) {
  if (page_.is_bound()) {
    page_->OnStreamingSessionStateChanged(
        /*connected=*/false, /*session_id=*/"",
        base::StrCat({"TTC error code ",
                      base::NumberToString(static_cast<int>(error))}));
  }
}

void AiOverlayDialogPageHandler::OnTranscriptions(
    const std::string& input_transcription,
    const std::string& output_transcription) {
  if (page_.is_bound()) {
    page_->OnTranscriptions(input_transcription, output_transcription);
  }
}

void AiOverlayDialogPageHandler::OnAudioOutput(
    base::span<const int16_t> audio_data,
    int64_t sequence_number) {
  if (page_.is_bound()) {
    mojo_base::BigBuffer buffer(base::as_byte_span(audio_data));
    page_->OnAudioOutput(std::move(buffer), sequence_number);
  }
}

void AiOverlayDialogPageHandler::OnGenerationStateChanged(bool started,
                                                          bool completed,
                                                          bool interrupted) {
  if (page_.is_bound()) {
    page_->OnGenerationStateChanged(started, completed, interrupted);
  }
}

void AiOverlayDialogPageHandler::OnModelTurnStateUpdate(
    ModelTurnStateUpdate update,
    int64_t generation_id) {}

void AiOverlayDialogPageHandler::OnUserTurnStateUpdate(
    UserTurnStateUpdate update) {}

void AiOverlayDialogPageHandler::ExecuteTool(
    const ToolRequest& tool_request,
    ToolResponseCallback response_callback) {
  const std::string& name = tool_request.name;
  const base::DictValue& arguments = tool_request.arguments;
  VLOG(1) << "AiOverlayDialogPageHandler executing tool: name=" << name
          << ", args=" << arguments;

  auto send_error = [&response_callback](std::string error_message) {
    std::move(response_callback).Run(ToolFailure(std::move(error_message)));
  };

  auto send_status_ok = [&response_callback]() {
    std::move(response_callback).Run(ToolResponse::Success());
  };

  auto make_status_cb = [](ToolResponseCallback callback) {
    return base::BindOnce(
        [](ToolResponseCallback cb,
           base::expected<std::monostate, std::string> result) {
          std::move(cb).Run(result.has_value()
                                ? ToolResponse::Success()
                                : ToolFailure(std::move(result.error())));
        },
        std::move(callback));
  };

  std::optional<int> dom_id;
  if (auto id = arguments.FindInt("dom_node_id")) {
    dom_id = *id;
  } else if (auto* val = arguments.Find("dom_node_id")) {
    if (val->is_double()) {
      dom_id = static_cast<int>(val->GetDouble());
    } else if (val->is_string()) {
      int parsed = 0;
      if (base::StringToInt(val->GetString(), &parsed)) {
        dom_id = parsed;
      }
    }
  }

  // Handle overlay-level and controller-level tools.
  if (name == "close_voice_interface") {
    AiOverlayDialogController* controller =
        AiOverlayDialogController::From(browser_);
    if (controller) {
      controller->CloseOverlay();
    }
    send_status_ok();
    return;
  }

  if (name == "remember_this") {
    const std::string* key = arguments.FindString("key");
    const std::string* val = arguments.FindString("value");
    if (!key || key->empty() || !val) {
      send_error("Missing key or value");
      return;
    }
    AiOverlayDialogController* controller =
        AiOverlayDialogController::From(browser_);
    if (!controller) {
      send_error("Controller not available");
      return;
    }
    controller->SetRememberedNote(*key, *val);
    send_status_ok();
    return;
  }

  if (name == "forget_this") {
    const std::string* key = arguments.FindString("key");
    if (!key || key->empty()) {
      send_error("Missing key");
      return;
    }
    AiOverlayDialogController* controller =
        AiOverlayDialogController::From(browser_);
    if (!controller) {
      send_error("Controller not available");
      return;
    }
    controller->SetRememberedNote(*key, "");
    send_status_ok();
    return;
  }

  // Handle browser tools.
  AiOverlayTools* tools = untrusted_ui_ ? untrusted_ui_->tools() : nullptr;
  if (!tools) {
    send_error("AiOverlayTools unavailable");
    return;
  }

  if (name == "open_url") {
    const std::string* url = arguments.FindString("url");
    bool new_tab = arguments.FindBool("new_tab").value_or(false);
    if (!url) {
      send_error("Missing url parameter");
      return;
    }
    tools->OpenUrl(*url, new_tab, make_status_cb(std::move(response_callback)));
    return;
  }

  if (name == "follow_link") {
    const std::string* id = arguments.FindString("id");
    if (!id) {
      send_error("Missing id parameter");
      return;
    }
    tools->FollowLink(*id, make_status_cb(std::move(response_callback)));
    return;
  }

  if (name == "perform_search") {
    const std::string* query = arguments.FindString("query");
    bool new_tab = arguments.FindBool("new_tab").value_or(false);
    if (!query) {
      send_error("Missing query parameter");
      return;
    }
    tools->PerformSearch(*query, new_tab,
                         make_status_cb(std::move(response_callback)));
    return;
  }

  if (name == "switch_tab") {
    const std::string* query = arguments.FindString("query");
    if (!query) {
      send_error("Missing query parameter");
      return;
    }
    tools->SwitchTab(
        *query,
        base::BindOnce(
            [](ToolResponseCallback cb,
               base::expected<ai_overlay_dialog::mojom::SwitchTabResultPtr,
                              std::string> result) {
              if (!result.has_value() || !result.value()) {
                std::move(cb).Run(ToolFailure(
                    result.has_value() ? "Null result" : result.error()));
                return;
              }
              base::DictValue dict;
              dict.Set("title", result.value()->title);
              dict.Set("url", result.value()->url.spec());
              dict.Set("tab_id", result.value()->tab_id);
              std::move(cb).Run(ToolResponse::Success(std::move(dict)));
            },
            std::move(response_callback)));
    return;
  }

  if (name == "close_current_tab") {
    tools->CloseCurrentTab(make_status_cb(std::move(response_callback)));
    return;
  }

  if (name == "go_back") {
    tools->GoBack(make_status_cb(std::move(response_callback)));
    return;
  }

  if (name == "go_forward") {
    tools->GoForward(make_status_cb(std::move(response_callback)));
    return;
  }

  if (name == "reload_page") {
    tools->ReloadPage(make_status_cb(std::move(response_callback)));
    return;
  }

  if (name == "find_and_highlight") {
    const std::string* query = arguments.FindString("query");
    if (!query) {
      send_error("Missing query parameter");
      return;
    }
    tools->FindAndHighlight(*query,
                            make_status_cb(std::move(response_callback)));
    return;
  }

  if (name == "scroll") {
    const std::string* gran_str = arguments.FindString("granularity");
    double magnitude = arguments.FindDouble("magnitude").value_or(0.0);
    ai_overlay_dialog::mojom::ScrollGranularity granularity =
        (gran_str && *gran_str == "document")
            ? ai_overlay_dialog::mojom::ScrollGranularity::kDocument
            : ai_overlay_dialog::mojom::ScrollGranularity::kPage;
    tools->Scroll(granularity, magnitude,
                  make_status_cb(std::move(response_callback)));
    return;
  }

  if (name == "play_video") {
    tools->PlayVideo(make_status_cb(std::move(response_callback)));
    return;
  }

  if (name == "pause_video") {
    tools->PauseVideo(make_status_cb(std::move(response_callback)));
    return;
  }

  if (name == "seek_to_timestamp") {
    const std::string* timecode = arguments.FindString("timecode");
    if (!timecode) {
      send_error("Missing timecode parameter");
      return;
    }
    tools->SeekToTimestamp(*timecode,
                           make_status_cb(std::move(response_callback)));
    return;
  }

  if (name == "translate_page") {
    const std::string* lang = arguments.FindString("target_language");
    tools->TranslatePage(lang ? *lang : std::string(),
                         make_status_cb(std::move(response_callback)));
    return;
  }

  if (name == "add_bookmark") {
    tools->AddBookmark(make_status_cb(std::move(response_callback)));
    return;
  }

  if (name == "remove_bookmark") {
    tools->RemoveBookmark(make_status_cb(std::move(response_callback)));
    return;
  }

  if (name == "open_page") {
    const std::string* query = arguments.FindString("query");
    if (!query) {
      send_error("Missing query parameter");
      return;
    }
    tools->OpenPage(
        *query, base::BindOnce(
                    [](ToolResponseCallback cb,
                       base::expected<std::string, std::string> result) {
                      if (!result.has_value()) {
                        std::move(cb).Run(ToolFailure(result.error()));
                        return;
                      }
                      std::optional<base::DictValue> parsed =
                          base::JSONReader::ReadDict(
                              result.value(),
                              base::JSON_PARSE_CHROMIUM_EXTENSIONS);
                      base::DictValue dict;
                      if (parsed) {
                        dict = std::move(*parsed);
                      } else {
                        dict.Set("result", result.value());
                      }
                      std::move(cb).Run(ToolResponse::Success(std::move(dict)));
                    },
                    std::move(response_callback)));
    return;
  }

  if (name == "set_text") {
    const std::string* text = arguments.FindString("text");
    if (!dom_id.has_value() || !text) {
      send_error("Missing dom_node_id or text parameter");
      return;
    }
    tools->SetText(blink::DOMNodeIdType(*dom_id), *text,
                   make_status_cb(std::move(response_callback)));
    return;
  }

  if (name == "click_element") {
    if (!dom_id.has_value()) {
      send_error("Missing dom_node_id parameter");
      return;
    }
    tools->ClickElement(blink::DOMNodeIdType(*dom_id),
                        make_status_cb(std::move(response_callback)));
    return;
  }

  if (name == "set_fullscreen") {
    bool fullscreen = arguments.FindBool("fullscreen").value_or(true);
    tools->SetFullscreen(fullscreen,
                         make_status_cb(std::move(response_callback)));
    return;
  }

  if (name == "select_option") {
    const std::string* value = arguments.FindString("value");
    if (!dom_id.has_value() || !value) {
      send_error("Missing dom_node_id or value parameter");
      return;
    }
    tools->SelectOption(blink::DOMNodeIdType(*dom_id), *value,
                        make_status_cb(std::move(response_callback)));
    return;
  }

  if (name == "open_gemini_panel" || name == "invoke_glic") {
    const std::string* prompt = arguments.FindString("prompt");
    if (!prompt) {
      send_error("Missing prompt parameter");
      return;
    }
    tools->OpenGeminiPanel(
        *prompt,
        base::BindOnce(
            [](ToolResponseCallback cb,
               base::expected<std::string, std::string> result) {
              if (!result.has_value()) {
                std::move(cb).Run(ToolFailure(result.error()));
                return;
              }
              base::DictValue dict;
              dict.Set("message", result.value());
              std::move(cb).Run(ToolResponse::Success(std::move(dict)));
            },
            std::move(response_callback)));
    return;
  }

  if (base::StartsWith(name, "webmcp_")) {
    std::string raw_tool_name = name.substr(7);
    ExecuteWebMcpTool(
        raw_tool_name, base::Value(arguments.Clone()),
        base::BindOnce(
            [](ToolResponseCallback cb,
               base::expected<base::Value, std::string> result) {
              if (!result.has_value()) {
                std::move(cb).Run(ToolFailure(result.error()));
                return;
              }
              base::DictValue dict;
              dict.Set("status", "ok");
              dict.Set("result", std::move(result.value()));
              std::move(cb).Run(ToolResponse::Success(std::move(dict)));
            },
            std::move(response_callback)));
    return;
  }

  send_error(base::StrCat({"Unknown tool: ", name}));
}

void AiOverlayDialogPageHandler::OnToolCallBatch(
    std::vector<PendingToolCall> tool_calls) {
  for (PendingToolCall& tool_call : tool_calls) {
    ExecuteTool(tool_call.request, std::move(tool_call.callback));
  }
}

void AiOverlayDialogPageHandler::OnJournalEvent(
    const ServerJournalEvent& journal_event) {}

}  // namespace ttc
