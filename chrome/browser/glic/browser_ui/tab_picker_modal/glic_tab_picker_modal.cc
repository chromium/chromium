// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/browser_ui/tab_picker_modal/glic_tab_picker_modal.h"

#include <string>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/task/single_thread_task_runner.h"
#include "build/build_config.h"
#include "chrome/browser/glic/browser_ui/glic_modal.h"
#include "chrome/browser/glic/tab_picker/glic_tab_picker_ui.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "components/url_formatter/elide_url.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_controller.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace glic {
namespace {

constexpr gfx::Size kTabPickerModalSize(640, 550);

struct ModalCopy {
  std::u16string heading;
  std::u16string privacy_note;
};

ModalCopy BuildModalCopy(tabs::TabInterface& host_tab,
                         const base::flat_set<tabs::TabHandle>& excluded_tabs) {
  if (excluded_tabs.contains(host_tab.GetHandle())) {
    if (content::WebContents* contents = host_tab.GetContents()) {
      const GURL& url = contents->GetLastCommittedURL();
      if (url.SchemeIsHTTPOrHTTPS()) {
        std::u16string formatted_host =
            url_formatter::FormatUrlForSecurityDisplay(
                url, url_formatter::SchemeDisplay::OMIT_HTTP_AND_HTTPS);
        if (!formatted_host.empty()) {
          return {l10n_util::GetStringFUTF16(
                      IDS_GLIC_TAB_PICKER_TITLE_WITH_ORIGIN, formatted_host),
                  l10n_util::GetStringUTF16(IDS_GLIC_TAB_PICKER_PRIVACY_NOTE)};
        }
      }
    }
  }
  return {l10n_util::GetStringUTF16(IDS_GLIC_TAB_PICKER_TITLE_DEFAULT),
          l10n_util::GetStringUTF16(IDS_GLIC_TAB_PICKER_PRIVACY_NOTE_DEFAULT)};
}

class GlicTabPickerModal final : public GlicModal,
                                 public GlicTabPickerDelegate,
                                 public content::WebContentsObserver {
 public:
  GlicTabPickerModal(tabs::TabHandle host_tab_handle,
                     content::WebContents* host_contents,
                     std::unique_ptr<GlicTabPickerModel> model,
                     base::flat_set<tabs::TabHandle> excluded_tabs,
                     ModalCopy copy)
      : content::WebContentsObserver(host_contents),
        host_tab_handle_(host_tab_handle),
        initial_host_origin_(
            host_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin()),
        model_(std::move(model)),
        excluded_tabs_(std::move(excluded_tabs)),
        copy_(std::move(copy)) {}

  GlicTabPickerModal(const GlicTabPickerModal&) = delete;
  GlicTabPickerModal& operator=(const GlicTabPickerModal&) = delete;

  ~GlicTabPickerModal() override {
    is_closing_ = true;
    Observe(nullptr);
    weak_ptr_factory_.InvalidateWeakPtrs();
    // Tear down the inner modal WebContents/WebUI before destroying the model
    // so any subscriptions held by `GlicTabPickerPageHandler` are released
    // before `model_` is freed.
    inner_modal_.reset();
    model_.reset();
  }

  void set_inner_modal(std::unique_ptr<GlicModal> inner_modal) {
    inner_modal_ = std::move(inner_modal);
  }

  base::WeakPtr<GlicTabPickerModal> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  // content::WebContentsObserver:
  void PrimaryPageChanged(content::Page& page) override {
    if (is_closing_) {
      return;
    }
    // `TabDialogManager`'s `close_on_navigate` only closes on eTLD+1 changes,
    // whereas `BuildModalCopy` names the full host. Close on any cross-origin
    // primary-page navigation (e.g. `gemini.google.com` -> `docs.google.com`)
    // so the consent heading never names a previous origin.
    if (!page.GetMainDocument().GetLastCommittedOrigin().IsSameOriginWith(
            initial_host_origin_)) {
      CloseModal();
    }
  }

  // GlicModal:
  void Close() override {
    is_closing_ = true;
    Observe(nullptr);
    if (std::unique_ptr<GlicModal> modal =
            std::exchange(inner_modal_, nullptr)) {
      modal->Close();
    }
  }

  void Activate() override {
    if (inner_modal_) {
      inner_modal_->Activate();
    }
  }

  void ShowContent() override {
    if (inner_modal_) {
      inner_modal_->ShowContent();
    }
  }

  content::WebContents* GetWebContents() const override {
    return inner_modal_ ? inner_modal_->GetWebContents() : nullptr;
  }

#if BUILDFLAG(IS_ANDROID)
  void SimulateDismissingForTesting() override {
    if (inner_modal_) {
      inner_modal_->SimulateDismissingForTesting();  // IN-TEST
    }
  }
#endif

  // GlicTabPickerDelegate:
  tabs::TabHandle GetHostTabHandle() const override { return host_tab_handle_; }

  const base::flat_set<tabs::TabHandle>& GetExcludedTabs() const override {
    return excluded_tabs_;
  }

  std::u16string GetHeadingText() const override { return copy_.heading; }

  std::u16string GetPrivacyNoteText() const override {
    return copy_.privacy_note;
  }

  base::flat_set<tabs::TabHandle> GetSelectedTabs() const override {
    return model_ ? model_->GetSelectedTabs()
                  : base::flat_set<tabs::TabHandle>();
  }

  uint32_t GetMaxSelectedTabs() const override {
    return model_ ? model_->GetMaxSelectedTabs() : 0;
  }

  base::CallbackListSubscription AddSelectionChangedCallback(
      base::RepeatingClosure callback) override {
    return model_ ? model_->AddSelectionChangedCallback(std::move(callback))
                  : base::CallbackListSubscription();
  }

  void ApplySelectionChanges(
      base::span<const tabs::TabHandle> tabs_to_deselect,
      base::span<const tabs::TabHandle> tabs_to_select) override {
    if (is_closing_ || !model_) {
      return;
    }
    model_->ApplySelectionChanges(tabs_to_deselect, tabs_to_select);
  }

  void CloseModal() override {
    if (is_closing_ || !inner_modal_) {
      return;
    }
    is_closing_ = true;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&GlicTabPickerModal::Close,
                                  weak_ptr_factory_.GetWeakPtr()));
  }

 private:
  const tabs::TabHandle host_tab_handle_;
  const url::Origin initial_host_origin_;
  std::unique_ptr<GlicTabPickerModel> model_;
  const base::flat_set<tabs::TabHandle> excluded_tabs_;
  const ModalCopy copy_;
  bool is_closing_ = false;
  std::unique_ptr<GlicModal> inner_modal_;
  base::WeakPtrFactory<GlicTabPickerModal> weak_ptr_factory_{this};
};

}  // namespace

std::unique_ptr<GlicModal> ShowGlicTabPickerModal(
    tabs::TabInterface& host_tab,
    std::unique_ptr<GlicTabPickerModel> model,
    base::flat_set<tabs::TabHandle> excluded_tabs,
    base::OnceClosure on_closed) {
  CHECK(model);

  content::WebContents* host_contents = host_tab.GetContents();
  if (!host_contents || !GlicTabPickerUIConfig().IsWebUIEnabled(
                            host_contents->GetBrowserContext())) {
    return nullptr;
  }

  ModalCopy copy = BuildModalCopy(host_tab, excluded_tabs);
  std::u16string accessible_title = copy.heading;

  auto modal_wrapper = std::make_unique<GlicTabPickerModal>(
      host_tab.GetHandle(), host_contents, std::move(model),
      std::move(excluded_tabs), std::move(copy));
  base::WeakPtr<GlicTabPickerDelegate> weak_delegate =
      modal_wrapper->GetWeakPtr();

  GlicModal::Params params;
  params.content_url = GURL(chrome::kChromeUIGlicTabPickerURL);
  params.initial_size = kTabPickerModalSize;
  params.min_size = kTabPickerModalSize;
  params.max_size = kTabPickerModalSize;
  params.portrait_max_size_dp = kTabPickerModalSize;
  params.landscape_max_size_dp = kTabPickerModalSize;
  params.size_to_content = false;
  params.close_on_navigate = true;
  params.focus_web_view_on_open = true;
  params.accessible_title = std::move(accessible_title);
  params.on_closed = std::move(on_closed);
  params.on_webui_created = base::BindOnce(
      [](base::WeakPtr<GlicTabPickerDelegate> delegate,
         content::WebUI* web_ui) {
        if (!web_ui) {
          return;
        }
        if (content::WebUIController* raw_controller =
                web_ui->GetController()) {
          if (GlicTabPickerUI* controller =
                  raw_controller->GetAs<GlicTabPickerUI>()) {
            controller->Initialize(std::move(delegate));
            return;
          }
        }
        GlicTabPickerUI::SetDelegateForWebContents(web_ui->GetWebContents(),
                                                   std::move(delegate));
      },
      std::move(weak_delegate));

  std::unique_ptr<GlicModal> inner_modal =
      GlicModal::Show(host_tab, std::move(params));
  if (!inner_modal) {
    return nullptr;
  }

  modal_wrapper->set_inner_modal(std::move(inner_modal));
  return modal_wrapper;
}

}  // namespace glic
