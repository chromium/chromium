// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/values_test_util.h"
#include "base/time/time.h"
#include "chrome/browser/glic/browser_ui/glic_modal.h"
#include "chrome/browser/glic/browser_ui/tab_picker_modal/glic_tab_picker_modal.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/tab_picker/glic_tab_picker_ui.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/glic/test_support/scoped_page_context_eligibility.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/page_context_eligibility_helper.h"
#include "chrome/browser/ui/thumbnails/thumbnail_image.h"
#include "chrome/browser/ui/thumbnails/thumbnail_tab_helper.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/enterprise/data_controls/core/browser/prefs.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_observer.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/common/extension_features.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace glic {
namespace {

struct SelectionChangeCall {
  std::vector<tabs::TabHandle> deselected;
  std::vector<tabs::TabHandle> selected;
};

class FakeTabPickerStore {
 public:
  FakeTabPickerStore() = default;
  ~FakeTabPickerStore() = default;

  void SeedSelectedTabs(std::vector<tabs::TabHandle> handles) {
    selected_handles_.clear();
    for (const auto& handle : handles) {
      selected_handles_.insert(handle);
    }
  }

  void SetMaxSelectedTabs(uint32_t max_selected_tabs) {
    max_selected_tabs_ = max_selected_tabs;
  }

  void SelectExternal(tabs::TabHandle handle) {
    selected_handles_.insert(handle);
    callbacks_.Notify();
  }

  void DeselectExternal(tabs::TabHandle handle) {
    selected_handles_.erase(handle);
    callbacks_.Notify();
  }

  std::unique_ptr<GlicTabPickerModel> CreateModel() {
    return std::make_unique<Model>(weak_ptr_factory_.GetWeakPtr());
  }

  const base::flat_set<tabs::TabHandle>& selected_handles() const {
    return selected_handles_;
  }
  const std::vector<SelectionChangeCall>& change_calls() const {
    return change_calls_;
  }

 private:
  class Model final : public GlicTabPickerModel {
   public:
    explicit Model(base::WeakPtr<FakeTabPickerStore> store)
        : store_(std::move(store)) {}
    ~Model() override = default;

    base::flat_set<tabs::TabHandle> GetSelectedTabs() const override {
      return store_ ? store_->selected_handles_
                    : base::flat_set<tabs::TabHandle>();
    }

    uint32_t GetMaxSelectedTabs() const override {
      return store_ ? store_->max_selected_tabs_ : 0;
    }

    base::CallbackListSubscription AddSelectionChangedCallback(
        base::RepeatingClosure callback) override {
      return store_ ? store_->callbacks_.Add(std::move(callback))
                    : base::CallbackListSubscription();
    }

    void ApplySelectionChanges(
        base::span<const tabs::TabHandle> tabs_to_deselect,
        base::span<const tabs::TabHandle> tabs_to_select) override {
      if (!store_) {
        return;
      }
      SelectionChangeCall call;
      for (const auto& handle : tabs_to_deselect) {
        call.deselected.push_back(handle);
        store_->selected_handles_.erase(handle);
      }
      for (const auto& handle : tabs_to_select) {
        call.selected.push_back(handle);
        if (store_->selected_handles_.size() < store_->max_selected_tabs_) {
          store_->selected_handles_.insert(handle);
        }
      }
      store_->change_calls_.push_back(std::move(call));
      store_->callbacks_.Notify();
    }

   private:
    base::WeakPtr<FakeTabPickerStore> store_;
  };

  uint32_t max_selected_tabs_ = 5;
  base::flat_set<tabs::TabHandle> selected_handles_;
  std::vector<SelectionChangeCall> change_calls_;
  base::RepeatingClosureList callbacks_;
  base::WeakPtrFactory<FakeTabPickerStore> weak_ptr_factory_{this};
};

std::unique_ptr<net::test_server::HttpResponse> HandleTestPageRequest(
    const net::test_server::HttpRequest& request) {
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content_type("text/html");
  std::string title = "Test Page";
  if (auto query_pos = request.relative_url.find("title=");
      query_pos != std::string::npos) {
    title = request.relative_url.substr(query_pos + 6);
    std::replace(title.begin(), title.end(), '+', ' ');
  }
  response->set_content(base::StrCat(
      {"<!doctype html><html><head><title>", title,
       "</title></head><body style='background:#2468ac;color:#fff'><h1>", title,
       "</h1></body></html>"}));
  return response;
}

enum class HoverCardImagesMode {
  kEnabled,
  kDisabled,
};

class GlicTabPickerDialogBrowserTest : public InProcessBrowserTest {
 public:
  GlicTabPickerDialogBrowserTest()
      : GlicTabPickerDialogBrowserTest(HoverCardImagesMode::kEnabled) {}
  ~GlicTabPickerDialogBrowserTest() override = default;

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&HandleTestPageRequest));
    ASSERT_TRUE(embedded_test_server()->Start());
  }

 protected:
  explicit GlicTabPickerDialogBrowserTest(HoverCardImagesMode mode) {
    std::vector<base::test::FeatureRefAndParams> enabled = {
        {extensions_features::kApiGlicPrivateTabSharing,
         {{"disable_context_sharing_list",
           "blocked-denylist.test, /secret-denied/"}}}};
    std::vector<base::test::FeatureRef> disabled;
    if (mode == HoverCardImagesMode::kEnabled) {
      enabled.push_back({features::kTabHoverCardImages, {}});
    } else {
      disabled.push_back(features::kTabHoverCardImages);
    }
    feature_list_.InitWithFeaturesAndParameters(enabled, disabled);
  }
  GURL MakePageUrl(const std::string& host, const std::string& title) {
    std::string encoded_title = title;
    std::replace(encoded_title.begin(), encoded_title.end(), ' ', '+');
    return embedded_test_server()->GetURL(host, "/page?title=" + encoded_title);
  }

  tabs::TabInterface* AddTabWithTitle(BrowserWindowInterface* target_browser,
                                      const std::string& host,
                                      const std::string& title) {
    TabListInterface* tab_list = TabListInterface::From(target_browser);
    if (!tab_list) {
      ADD_FAILURE() << "Missing TabListInterface";
      return nullptr;
    }
    int index = tab_list->GetTabCount();
    if (!AddTabAtIndexToBrowser(target_browser, index, MakePageUrl(host, title),
                                ui::PAGE_TRANSITION_LINK)) {
      ADD_FAILURE() << "AddTabAtIndexToBrowser failed";
      return nullptr;
    }
    return tab_list->GetTab(index);
  }

  bool WaitForAppCondition(content::WebContents* wc,
                           const std::string& predicate_body) {
    content::EvalJsResult result =
        content::EvalJs(wc, base::StrCat({R"js((async () => {
          await customElements.whenDefined('glic-tab-picker-app');
          const app = document.querySelector('glic-tab-picker-app');
          if (!app) {
            throw new Error('Missing glic-tab-picker-app element');
          }
          await app.updateComplete;
          const root = app.shadowRoot;
          if (!root) {
            throw new Error('Missing glic-tab-picker-app shadowRoot');
          }
          const check = () => {
            )js",
                                          predicate_body, R"js(
          };
          if (check()) {
            return true;
          }
          return await new Promise((resolve, reject) => {
            const observer = new MutationObserver(async () => {
              try {
                await app.updateComplete;
                if (check()) {
                  observer.disconnect();
                  resolve(true);
                }
              } catch (e) {
                observer.disconnect();
                reject(e);
              }
            });
            observer.observe(app, {attributes: true});
            observer.observe(root, {
              childList: true,
              subtree: true,
              attributes: true,
              characterData: true,
            });
          });
        })())js"}));
    EXPECT_TRUE(result.is_ok()) << result.ExtractError();
    return result.is_ok() && result.ExtractBool();
  }

  bool WaitForDecodedPreviewImage(content::WebContents* wc) {
    content::EvalJsResult result = EvalAppJs(wc, R"js(
      for (let attempt = 0; attempt < 5; ++attempt) {
        const img = root.getElementById('previewImage');
        if (!img || !img.src.startsWith('blob:')) {
          throw new Error('Missing blob previewImage');
        }
        const srcBefore = img.src;
        try {
          await img.decode();
          return img.naturalWidth > 0;
        } catch (e) {
          const current = root.getElementById('previewImage');
          if (!current || current.src === srcBefore) {
            throw e;
          }
        }
      }
      throw new Error('Preview image src changed repeatedly during decode');
    )js");
    EXPECT_TRUE(result.is_ok()) << result.ExtractError();
    return result.is_ok() && result.ExtractBool();
  }

  content::WebContents* WaitForPickerReady(GlicModal* modal,
                                           int expected_tab_rows) {
    content::WebContents* wc = modal->GetWebContents();
    if (!wc || !content::WaitForLoadStop(wc)) {
      return nullptr;
    }
    if (!WaitForAppCondition(wc, content::JsReplace(
                                     R"js(
                      return app.hasAttribute('initialized') &&
                             root.querySelectorAll('.tab-row').length === $1 &&
                             Boolean(root.getElementById('shareButton'));
                    )js",
                                     expected_tab_rows))) {
      return nullptr;
    }
    return wc;
  }

  content::EvalJsResult EvalAppJs(content::WebContents* wc,
                                  const std::string& body) {
    return content::EvalJs(wc, base::StrCat({R"js((async () => {
          await customElements.whenDefined('glic-tab-picker-app');
          const app = document.querySelector('glic-tab-picker-app');
          if (!app) {
            throw new Error('Missing glic-tab-picker-app element');
          }
          await app.updateComplete;
          const root = app.shadowRoot;
          if (!root) {
            throw new Error('Missing glic-tab-picker-app shadowRoot');
          }
          )js",
                                             body, "})()"}));
  }

  void ClickButton(content::WebContents* wc, const std::string& button_id) {
    ASSERT_EQ(true, EvalAppJs(wc, content::JsReplace(
                                      R"js(
                                        const btn = root.getElementById($1);
                                        if (!btn) {
                                          throw new Error(
                                              'Missing button: ' + $1);
                                        }
                                        return true;
                                      )js",
                                      button_id)));
    content::ExecuteScriptAsync(wc, content::JsReplace(
                                        R"js(
                  document.querySelector('glic-tab-picker-app')
                      .shadowRoot.getElementById($1).click();
                )js",
                                        button_id));
  }

  void ClickTabCheckbox(content::WebContents* wc, tabs::TabHandle handle) {
    ASSERT_TRUE(EvalAppJs(wc, content::JsReplace(
                                  R"js(
                                    const cb = root.querySelector(
                                        `[data-tab-id="$1"] .tab-checkbox`);
                                    if (!cb) {
                                      throw new Error(
                                          'Missing checkbox: ' + $1);
                                    }
                                    cb.click();
                                    await app.updateComplete;
                                    return true;
                                  )js",
                                  handle.raw_value()))
                    .ExtractBool());
  }

  bool IsTabCheckboxChecked(content::WebContents* wc, tabs::TabHandle handle) {
    content::EvalJsResult result = EvalAppJs(wc, content::JsReplace(
                                                     R"js(
                            const cb = root.querySelector(
                                `[data-tab-id="$1"] .tab-checkbox`);
                            if (!cb) {
                              throw new Error('Missing checkbox: ' + $1);
                            }
                            return cb.checked;
                          )js",
                                                     handle.raw_value()));
    EXPECT_TRUE(result.is_ok()) << result.ExtractError();
    return result.is_ok() && result.ExtractBool();
  }

  bool IsTabCheckboxDisabled(content::WebContents* wc, tabs::TabHandle handle) {
    content::EvalJsResult result = EvalAppJs(wc, content::JsReplace(
                                                     R"js(
                            const cb = root.querySelector(
                                `[data-tab-id="$1"] .tab-checkbox`);
                            if (!cb) {
                              throw new Error('Missing checkbox: ' + $1);
                            }
                            return cb.getAttribute('aria-disabled') === 'true';
                          )js",
                                                     handle.raw_value()));
    EXPECT_TRUE(result.is_ok()) << result.ExtractError();
    return result.is_ok() && result.ExtractBool();
  }

 private:
  GlicTestEnvironment glic_test_environment_;
  base::test::ScopedFeatureList feature_list_;
};

class GlicTabPickerFeatureDisabledBrowserTest : public InProcessBrowserTest {
 public:
  GlicTabPickerFeatureDisabledBrowserTest() {
    feature_list_.InitAndDisableFeature(
        extensions_features::kApiGlicPrivateTabSharing);
  }
  ~GlicTabPickerFeatureDisabledBrowserTest() override = default;

 private:
  GlicTestEnvironment glic_test_environment_;
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicTabPickerFeatureDisabledBrowserTest,
                       ModalAndWebUIConfigRespectFeatureFlag) {
  tabs::TabInterface* host_tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(host_tab);
  EXPECT_FALSE(GlicTabPickerUIConfig().IsWebUIEnabled(
      host_tab->GetContents()->GetBrowserContext()));

  FakeTabPickerStore store;
  base::test::TestFuture<void> closed_future;
  EXPECT_EQ(ShowGlicTabPickerModal(*host_tab, store.CreateModel(),
                                   {host_tab->GetHandle()},
                                   closed_future.GetCallback()),
            nullptr);
}

IN_PROC_BROWSER_TEST_F(
    GlicTabPickerDialogBrowserTest,
    ShowsMultiWindowTabsExcludesHostHeadingGroupPillAndPreselection) {
  tabs::TabInterface* host_tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(host_tab);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), MakePageUrl("gemini.google.com", "Gemini App")));

  tabs::TabInterface* current_tab_1 =
      AddTabWithTitle(browser(), "docs.example.com", "Design Doc");
  ASSERT_TRUE(current_tab_1);
  tabs::TabInterface* current_tab_2 =
      AddTabWithTitle(browser(), "mail.example.com", "Inbox");
  ASSERT_TRUE(current_tab_2);

  TabListInterface* tab_list = TabListInterface::From(browser());
  ASSERT_TRUE(tab_list);
  std::optional<tab_groups::TabGroupId> group_id =
      tab_list->CreateTabGroup({current_tab_1->GetHandle()});
  ASSERT_TRUE(group_id.has_value());
  tab_list->SetTabGroupVisualData(
      *group_id, tab_groups::TabGroupVisualData(
                     u"Project", tab_groups::TabGroupColorId::kBlue));

  BrowserWindowInterface* other_browser = CreateBrowser(GetProfile());
  tabs::TabInterface* other_tab = other_browser->GetActiveTabInterface();
  ASSERT_TRUE(other_tab);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      other_browser, MakePageUrl("news.example.com", "Daily News")));

  tab_list->ActivateTab(host_tab->GetHandle());

  FakeTabPickerStore store;
  store.SeedSelectedTabs({current_tab_1->GetHandle()});

  base::test::TestFuture<void> closed_future;
  std::unique_ptr<GlicModal> modal = ShowGlicTabPickerModal(
      *host_tab, store.CreateModel(), {host_tab->GetHandle()},
      closed_future.GetCallback());
  ASSERT_TRUE(modal);

  content::WebContents* wc = WaitForPickerReady(modal.get(), 3);
  ASSERT_TRUE(wc);

  const std::string expected_heading =
      base::StrCat({"Share tabs with gemini.google.com:",
                    base::NumberToString(embedded_test_server()->port())});
  EXPECT_EQ(
      expected_heading,
      EvalAppJs(wc, "return root.getElementById('dialogTitle').textContent;"));

  EXPECT_EQ(
      2,
      EvalAppJs(
          wc,
          "return "
          "root.querySelectorAll('#currentWindowSection .tab-row').length;"));
  EXPECT_EQ(
      1, EvalAppJs(
             wc,
             "return "
             "root.querySelectorAll('#otherWindowsSection .tab-row').length;"));

  EXPECT_EQ(false, EvalAppJs(wc, content::JsReplace(
                                     "return Boolean(root.querySelector("
                                     "`[data-tab-id=\"$1\"]`));",
                                     host_tab->GetHandle().raw_value())));

  EXPECT_EQ("Project",
            EvalAppJs(wc, content::JsReplace(
                              R"js(
                      const row = root.querySelector(`[data-tab-id="$1"]`);
                      return row.querySelector('.tab-group-title')?.textContent
                          ?.trim() ?? '';
                    )js",
                              current_tab_1->GetHandle().raw_value())));
  EXPECT_THAT(EvalAppJs(wc, content::JsReplace(
                                R"js(
                      const row = root.querySelector(`[data-tab-id="$1"]`);
                      return row.querySelector('.tab-group-dot')
                          ?.getAttribute('style') ?? '';
                    )js",
                                current_tab_1->GetHandle().raw_value()))
                  .ExtractString(),
              testing::HasSubstr("blue"));

  EXPECT_TRUE(IsTabCheckboxChecked(wc, current_tab_1->GetHandle()));
  EXPECT_FALSE(IsTabCheckboxChecked(wc, current_tab_2->GetHandle()));
  EXPECT_FALSE(IsTabCheckboxChecked(wc, other_tab->GetHandle()));
  EXPECT_EQ(
      "Share (1)",
      EvalAppJs(
          wc, "return root.getElementById('shareButton').textContent.trim();"));

  modal->Close();
  EXPECT_TRUE(closed_future.Wait());
}

IN_PROC_BROWSER_TEST_F(GlicTabPickerDialogBrowserTest,
                       SidePanelFallbackHeadingWhenHostTabNotExcluded) {
  tabs::TabInterface* host_tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(host_tab);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), MakePageUrl("example.com", "Host Tab")));

  FakeTabPickerStore store;
  base::test::TestFuture<void> closed_future;
  std::unique_ptr<GlicModal> modal = ShowGlicTabPickerModal(
      *host_tab, store.CreateModel(), {}, closed_future.GetCallback());
  ASSERT_TRUE(modal);

  content::WebContents* wc = WaitForPickerReady(modal.get(), 1);
  ASSERT_TRUE(wc);
  EXPECT_EQ(
      "Share tabs with Gemini",
      EvalAppJs(wc, "return root.getElementById('dialogTitle').textContent;"));

  modal->Close();
  EXPECT_TRUE(closed_future.Wait());
}

IN_PROC_BROWSER_TEST_F(GlicTabPickerDialogBrowserTest,
                       SearchFiltersByTitleDomainAndGroupTitle) {
  tabs::TabInterface* host_tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(host_tab);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), MakePageUrl("gemini.google.com", "Gemini App")));

  tabs::TabInterface* alpha_tab =
      AddTabWithTitle(browser(), "alpha.test", "Quarterly Planning");
  ASSERT_TRUE(alpha_tab);
  tabs::TabInterface* beta_tab =
      AddTabWithTitle(browser(), "beta.test", "Release Notes");
  ASSERT_TRUE(beta_tab);
  tabs::TabInterface* gamma_tab =
      AddTabWithTitle(browser(), "gamma.test", "Budget Sheet");
  ASSERT_TRUE(gamma_tab);

  TabListInterface* tab_list = TabListInterface::From(browser());
  ASSERT_TRUE(tab_list);
  std::optional<tab_groups::TabGroupId> group_id =
      tab_list->CreateTabGroup({gamma_tab->GetHandle()});
  ASSERT_TRUE(group_id.has_value());
  tab_list->SetTabGroupVisualData(
      *group_id, tab_groups::TabGroupVisualData(
                     u"ResearchGroup", tab_groups::TabGroupColorId::kGreen));
  tab_list->ActivateTab(host_tab->GetHandle());

  FakeTabPickerStore store;
  base::test::TestFuture<void> closed_future;
  std::unique_ptr<GlicModal> modal = ShowGlicTabPickerModal(
      *host_tab, store.CreateModel(), {host_tab->GetHandle()},
      closed_future.GetCallback());
  ASSERT_TRUE(modal);

  content::WebContents* wc = WaitForPickerReady(modal.get(), 3);
  ASSERT_TRUE(wc);

  auto set_search = [&](const std::string& query) {
    ASSERT_EQ(true, EvalAppJs(wc, content::JsReplace(
                                      R"js(
                                        const input = root.getElementById(
                                            'searchInput');
                                        input.value = $1;
                                        input.dispatchEvent(new Event('input', {
                                          bubbles: true,
                                        }));
                                        await app.updateComplete;
                                        return true;
                                      )js",
                                      query)));
  };

  set_search("quarterly");
  EXPECT_EQ(1,
            EvalAppJs(wc, "return root.querySelectorAll('.tab-row').length;"));
  EXPECT_EQ(
      alpha_tab->GetHandle().raw_value(),
      EvalAppJs(
          wc, "return Number(root.querySelector('.tab-row').dataset.tabId);"));

  set_search("beta.test");
  EXPECT_EQ(1,
            EvalAppJs(wc, "return root.querySelectorAll('.tab-row').length;"));
  EXPECT_EQ(
      beta_tab->GetHandle().raw_value(),
      EvalAppJs(
          wc, "return Number(root.querySelector('.tab-row').dataset.tabId);"));

  set_search("researchgroup");
  EXPECT_EQ(1,
            EvalAppJs(wc, "return root.querySelectorAll('.tab-row').length;"));
  EXPECT_EQ(
      gamma_tab->GetHandle().raw_value(),
      EvalAppJs(
          wc, "return Number(root.querySelector('.tab-row').dataset.tabId);"));

  EXPECT_EQ(true, EvalAppJs(wc,
                            R"js(
                        root.getElementById('clearSearchButton').click();
                        await app.updateComplete;
                        return root.querySelectorAll('.tab-row').length === 3;
                      )js"));

  modal->Close();
  EXPECT_TRUE(closed_future.Wait());
}

IN_PROC_BROWSER_TEST_F(GlicTabPickerDialogBrowserTest,
                       LiveThumbnailPreviewUpdatesOnHover) {
  tabs::TabInterface* host_tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(host_tab);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), MakePageUrl("gemini.google.com", "Gemini App")));

  ASSERT_TRUE(AddTabWithTitle(browser(), "first.test", "First Tab"));
  tabs::TabInterface* second_tab =
      AddTabWithTitle(browser(), "second.test", "Second Tab");
  ASSERT_TRUE(second_tab);
  TabListInterface::From(browser())->ActivateTab(host_tab->GetHandle());

  ThumbnailTabHelper* helper = ThumbnailTabHelper::From(second_tab);
  ASSERT_TRUE(helper);
  ASSERT_TRUE(helper->thumbnail());

  FakeTabPickerStore store;
  base::test::TestFuture<void> closed_future;
  std::unique_ptr<GlicModal> modal = ShowGlicTabPickerModal(
      *host_tab, store.CreateModel(), {host_tab->GetHandle()},
      closed_future.GetCallback());
  ASSERT_TRUE(modal);

  content::WebContents* wc = WaitForPickerReady(modal.get(), 2);
  ASSERT_TRUE(wc);

  SkBitmap bitmap;
  bitmap.allocN32Pixels(160, 100);
  bitmap.eraseColor(SK_ColorBLUE);
  helper->thumbnail()->AssignSkBitmap(bitmap);

  EXPECT_EQ(true, EvalAppJs(wc, content::JsReplace(
                                    R"js(
                                const row = root.querySelector(
                                    `[data-tab-id="$1"]`);
                                if (!row) {
                                  throw new Error('Missing row: ' + $1);
                                }
                                row.dispatchEvent(new Event('pointerenter'));
                                await app.updateComplete;
                                return true;
                              )js",
                                    second_tab->GetHandle().raw_value())));

  EXPECT_TRUE(WaitForAppCondition(wc,
                                  R"js(
        const img = root.getElementById('previewImage');
        const title = root.querySelector('.preview-caption-title')?.textContent
            ?.trim();
        return title === 'Second Tab' &&
               Boolean(img && img.src.startsWith('blob:'));
      )js"));
  EXPECT_TRUE(WaitForDecodedPreviewImage(wc));

  modal->Close();
  EXPECT_TRUE(closed_future.Wait());
}

IN_PROC_BROWSER_TEST_F(GlicTabPickerDialogBrowserTest,
                       SurfaceCopyFallbackEncodesPreviewWhenCacheEmpty) {
  tabs::TabInterface* host_tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(host_tab);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), MakePageUrl("gemini.google.com", "Gemini App")));

  // Create a second browser window so `other_tab` remains actively composited
  // without a pre-seeded ThumbnailTabHelper bitmap.
  BrowserWindowInterface* other_browser = CreateBrowser(GetProfile());
  tabs::TabInterface* other_tab = other_browser->GetActiveTabInterface();
  ASSERT_TRUE(other_tab);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      other_browser, MakePageUrl("visual.test", "Live Composited Tab")));
  content::WaitForCopyableViewInWebContents(other_tab->GetContents());

  TabListInterface::From(browser())->ActivateTab(host_tab->GetHandle());

  FakeTabPickerStore store;
  base::test::TestFuture<void> closed_future;
  std::unique_ptr<GlicModal> modal = ShowGlicTabPickerModal(
      *host_tab, store.CreateModel(), {host_tab->GetHandle()},
      closed_future.GetCallback());
  ASSERT_TRUE(modal);

  content::WebContents* wc = WaitForPickerReady(modal.get(), 1);
  ASSERT_TRUE(wc);

  EXPECT_TRUE(WaitForAppCondition(wc,
                                  R"js(
        const img = root.getElementById('previewImage');
        return Boolean(img && img.src.startsWith('blob:'));
      )js"));
  EXPECT_TRUE(WaitForDecodedPreviewImage(wc));

  modal->Close();
  EXPECT_TRUE(closed_future.Wait());
}

class GlicTabPickerWithoutHoverCardImagesBrowserTest
    : public GlicTabPickerDialogBrowserTest {
 public:
  GlicTabPickerWithoutHoverCardImagesBrowserTest()
      : GlicTabPickerDialogBrowserTest(HoverCardImagesMode::kDisabled) {}
  ~GlicTabPickerWithoutHoverCardImagesBrowserTest() override = default;

 protected:
  void ExpectHiddenTabRendersDecodedPreviewAndReleasesKeepalive(
      tabs::TabInterface* host_tab,
      content::WebContents* target_contents) {
    FakeTabPickerStore store;
    base::test::TestFuture<void> closed_future;
    std::unique_ptr<GlicModal> modal = ShowGlicTabPickerModal(
        *host_tab, store.CreateModel(), {host_tab->GetHandle()},
        closed_future.GetCallback());
    ASSERT_TRUE(modal);

    content::WebContents* wc = WaitForPickerReady(modal.get(), 1);
    ASSERT_TRUE(wc);

    EXPECT_TRUE(WaitForAppCondition(wc,
                                    R"js(
          const img = root.getElementById('previewImage');
          return Boolean(img && img.src.startsWith('blob:'));
        )js"));
    EXPECT_TRUE(WaitForDecodedPreviewImage(wc));

    // The temporary hidden-capture keepalive must be released as soon as the
    // frame is copied, without making the background page report as visible.
    EXPECT_FALSE(target_contents->IsBeingCaptured());
    EXPECT_EQ(target_contents->GetVisibility(), content::Visibility::HIDDEN);
    EXPECT_EQ("hidden",
              content::EvalJs(target_contents, "document.visibilityState"));

    modal->Close();
    EXPECT_TRUE(closed_future.Wait());
  }
};

IN_PROC_BROWSER_TEST_F(GlicTabPickerWithoutHoverCardImagesBrowserTest,
                       SurfaceCopyWakesHiddenSameWindowBackgroundTab) {
  tabs::TabInterface* host_tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(host_tab);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), MakePageUrl("gemini.google.com", "Gemini App")));

  // Open a background tab in the same window without activating it (and with
  // `kTabHoverCardImages` disabled, matching macOS defaults) so it has neither
  // a `ThumbnailTabHelper` nor a pre-composited surface.
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), MakePageUrl("background.test", "Background Tab"),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));

  TabListInterface* tab_list = TabListInterface::From(browser());
  ASSERT_TRUE(tab_list);
  ASSERT_EQ(tab_list->GetTabCount(), 2);
  tabs::TabInterface* background_tab = tab_list->GetTab(1);
  ASSERT_TRUE(background_tab);
  ASSERT_EQ(browser()->GetActiveTabInterface(), host_tab);
  ASSERT_EQ(ThumbnailTabHelper::From(background_tab), nullptr);
  content::WebContents* background_contents = background_tab->GetContents();
  ASSERT_TRUE(background_contents);
  EXPECT_EQ(background_contents->GetVisibility(), content::Visibility::HIDDEN);

  ExpectHiddenTabRendersDecodedPreviewAndReleasesKeepalive(host_tab,
                                                           background_contents);
}

IN_PROC_BROWSER_TEST_F(GlicTabPickerWithoutHoverCardImagesBrowserTest,
                       SurfaceCopyWakesFrameEvictedSameWindowBackgroundTab) {
  tabs::TabInterface* host_tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(host_tab);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), MakePageUrl("gemini.google.com", "Gemini App")));

  // Visit a second tab so it paints a compositor frame, then switch back to
  // `host_tab` and evict all unlocked frames (simulating >5 open tabs on macOS
  // where `ThumbnailTabHelper` is absent and `IsSurfaceAvailableForCopy()`
  // remains true even after Viz evicts the surface).
  tabs::TabInterface* evicted_tab =
      AddTabWithTitle(browser(), "evicted.test", "Evicted Tab");
  ASSERT_TRUE(evicted_tab);
  ASSERT_EQ(ThumbnailTabHelper::From(evicted_tab), nullptr);
  content::WebContents* evicted_contents = evicted_tab->GetContents();
  ASSERT_TRUE(evicted_contents);
  content::WaitForCopyableViewInWebContents(evicted_contents);

  TabListInterface* tab_list = TabListInterface::From(browser());
  ASSERT_TRUE(tab_list);
  tab_list->ActivateTab(host_tab->GetHandle());
  ASSERT_EQ(evicted_contents->GetVisibility(), content::Visibility::HIDDEN);

  content::PurgeUnlockedCompositorFrames();
  ASSERT_TRUE(evicted_contents->GetRenderWidgetHostView());
  EXPECT_FALSE(
      evicted_contents->GetRenderWidgetHostView()->HasSavedCompositorFrame());

  ExpectHiddenTabRendersDecodedPreviewAndReleasesKeepalive(host_tab,
                                                           evicted_contents);
}

IN_PROC_BROWSER_TEST_F(GlicTabPickerWithoutHoverCardImagesBrowserTest,
                       SurfaceCopyDoesNotWakeNeedsReloadTab) {
  tabs::TabInterface* host_tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(host_tab);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), MakePageUrl("gemini.google.com", "Gemini App")));

  // Open an unloaded (`NeedsReload()`) background tab first so the picker
  // auto-previews it on open, plus a normal background tab second.
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), MakePageUrl("unloaded.test", "Unloaded Tab"),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), MakePageUrl("ready.test", "Ready Tab"),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));

  TabListInterface* tab_list = TabListInterface::From(browser());
  ASSERT_TRUE(tab_list);
  ASSERT_EQ(tab_list->GetTabCount(), 3);
  tabs::TabInterface* unloaded_tab = tab_list->GetTab(1);
  tabs::TabInterface* ready_tab = tab_list->GetTab(2);
  ASSERT_TRUE(unloaded_tab);
  ASSERT_TRUE(ready_tab);
  ASSERT_EQ(ThumbnailTabHelper::From(unloaded_tab), nullptr);
  content::WebContents* unloaded_contents = unloaded_tab->GetContents();
  ASSERT_TRUE(unloaded_contents);
  unloaded_contents->GetController().SetNeedsReload();
  ASSERT_TRUE(unloaded_contents->GetController().NeedsReload());

  class NavigationStartObserver final : public content::WebContentsObserver {
   public:
    explicit NavigationStartObserver(content::WebContents* contents)
        : content::WebContentsObserver(contents) {}
    ~NavigationStartObserver() override = default;

    void DidStartNavigation(
        content::NavigationHandle* navigation_handle) override {
      did_start_navigation_ = true;
    }

    bool did_start_navigation() const { return did_start_navigation_; }

   private:
    bool did_start_navigation_ = false;
  };
  NavigationStartObserver nav_observer(unloaded_contents);

  FakeTabPickerStore store;
  base::test::TestFuture<void> closed_future;
  std::unique_ptr<GlicModal> modal = ShowGlicTabPickerModal(
      *host_tab, store.CreateModel(), {host_tab->GetHandle()},
      closed_future.GetCallback());
  ASSERT_TRUE(modal);

  content::WebContents* wc = WaitForPickerReady(modal.get(), 2);
  ASSERT_TRUE(wc);

  // `unloaded_tab` is the initial preview tab. Flush the `PageHandler` pipe so
  // `SetPreviewTab(unloaded_tab)` has executed on the browser thread, then
  // wait past the 150ms hidden-tab wake debounce before asserting it was never
  // woken or reloaded.
  ASSERT_EQ(true, EvalAppJs(wc, R"js(
    const {BrowserProxyImpl} = await import('./browser_proxy.js');
    const {label} =
        await BrowserProxyImpl.getInstance().handler.getShareButtonLabel(1);
    return label.length > 0;
  )js"));
  base::test::TestFuture<void> debounce_elapsed;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, debounce_elapsed.GetCallback(), base::Milliseconds(300));
  ASSERT_TRUE(debounce_elapsed.Wait());

  EXPECT_EQ(true,
            EvalAppJs(wc,
                      "return !root.getElementById('previewImage') && "
                      "Boolean(root.getElementById('previewPlaceholder'));"));
  EXPECT_FALSE(nav_observer.did_start_navigation());
  EXPECT_FALSE(unloaded_contents->IsBeingCaptured());
  EXPECT_TRUE(unloaded_contents->GetController().NeedsReload());

  // Hovering `ready_tab` still renders its preview cleanly.
  EXPECT_EQ(true, EvalAppJs(wc, content::JsReplace(
                                    R"js(
                                const row = root.querySelector(
                                    `[data-tab-id="$1"]`);
                                row.dispatchEvent(new Event('pointerenter'));
                                await app.updateComplete;
                                return true;
                              )js",
                                    ready_tab->GetHandle().raw_value())));
  EXPECT_TRUE(WaitForAppCondition(wc,
                                  R"js(
        const img = root.getElementById('previewImage');
        return Boolean(img && img.src.startsWith('blob:'));
      )js"));
  EXPECT_TRUE(WaitForDecodedPreviewImage(wc));
  EXPECT_FALSE(nav_observer.did_start_navigation());
  EXPECT_FALSE(unloaded_contents->IsBeingCaptured());
  EXPECT_TRUE(unloaded_contents->GetController().NeedsReload());

  modal->Close();
  EXPECT_TRUE(closed_future.Wait());
}

IN_PROC_BROWSER_TEST_F(GlicTabPickerDialogBrowserTest,
                       ConfirmDiffSyncsSelectionAndShareZeroDeselectsAll) {
  tabs::TabInterface* host_tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(host_tab);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), MakePageUrl("gemini.google.com", "Gemini App")));

  tabs::TabInterface* tab1 = AddTabWithTitle(browser(), "one.test", "Tab One");
  ASSERT_TRUE(tab1);
  tabs::TabInterface* tab2 = AddTabWithTitle(browser(), "two.test", "Tab Two");
  ASSERT_TRUE(tab2);
  tabs::TabInterface* tab3 =
      AddTabWithTitle(browser(), "three.test", "Tab Three");
  ASSERT_TRUE(tab3);
  TabListInterface::From(browser())->ActivateTab(host_tab->GetHandle());

  FakeTabPickerStore store;
  store.SeedSelectedTabs({tab1->GetHandle(), tab2->GetHandle()});

  base::test::TestFuture<void> closed_future;
  std::unique_ptr<GlicModal> modal = ShowGlicTabPickerModal(
      *host_tab, store.CreateModel(), {host_tab->GetHandle()},
      closed_future.GetCallback());
  ASSERT_TRUE(modal);

  content::WebContents* wc = WaitForPickerReady(modal.get(), 3);
  ASSERT_TRUE(wc);

  // Uncheck tab1 (leave tab2 checked), check tab3.
  ClickTabCheckbox(wc, tab1->GetHandle());
  ClickTabCheckbox(wc, tab3->GetHandle());
  EXPECT_TRUE(WaitForAppCondition(wc,
                                  R"js(
        const btn = root.getElementById('shareButton');
        return Boolean(btn && btn.textContent.trim() === 'Share (2)');
      )js"));

  ClickButton(wc, "shareButton");
  EXPECT_TRUE(closed_future.Wait());
  modal.reset();

  ASSERT_EQ(store.change_calls().size(), 1u);
  EXPECT_THAT(store.change_calls()[0].deselected,
              testing::ElementsAre(tab1->GetHandle()));
  EXPECT_THAT(store.change_calls()[0].selected,
              testing::ElementsAre(tab3->GetHandle()));
  EXPECT_THAT(
      store.selected_handles(),
      testing::UnorderedElementsAre(tab2->GetHandle(), tab3->GetHandle()));

  // Reopen and uncheck everything so Share (with 0 selected) deselects all
  // remaining selected tabs.
  base::test::TestFuture<void> closed_future_zero;
  modal = ShowGlicTabPickerModal(*host_tab, store.CreateModel(),
                                 {host_tab->GetHandle()},
                                 closed_future_zero.GetCallback());
  ASSERT_TRUE(modal);
  wc = WaitForPickerReady(modal.get(), 3);
  ASSERT_TRUE(wc);

  ClickTabCheckbox(wc, tab2->GetHandle());
  ClickTabCheckbox(wc, tab3->GetHandle());
  EXPECT_TRUE(WaitForAppCondition(wc,
                                  R"js(
        const btn = root.getElementById('shareButton');
        return Boolean(btn && !btn.disabled &&
                       btn.textContent.trim() === 'Share');
      )js"));
  ClickButton(wc, "shareButton");

  EXPECT_TRUE(closed_future_zero.Wait());
  modal.reset();

  ASSERT_EQ(store.change_calls().size(), 2u);
  EXPECT_THAT(
      store.change_calls()[1].deselected,
      testing::UnorderedElementsAre(tab2->GetHandle(), tab3->GetHandle()));
  EXPECT_TRUE(store.change_calls()[1].selected.empty());
  EXPECT_TRUE(store.selected_handles().empty());
}

IN_PROC_BROWSER_TEST_F(
    GlicTabPickerDialogBrowserTest,
    CancelDoesNotModifySelectionAndLiveTabAdditionAndRemovalUpdatesDom) {
  tabs::TabInterface* host_tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(host_tab);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), MakePageUrl("gemini.google.com", "Gemini App")));

  tabs::TabInterface* tab1 = AddTabWithTitle(browser(), "one.test", "Tab One");
  ASSERT_TRUE(tab1);
  TabListInterface* tab_list = TabListInterface::From(browser());
  ASSERT_TRUE(tab_list);
  tab_list->ActivateTab(host_tab->GetHandle());

  FakeTabPickerStore store;
  store.SeedSelectedTabs({tab1->GetHandle()});

  base::test::TestFuture<void> closed_future;
  std::unique_ptr<GlicModal> modal = ShowGlicTabPickerModal(
      *host_tab, store.CreateModel(), {host_tab->GetHandle()},
      closed_future.GetCallback());
  ASSERT_TRUE(modal);

  content::WebContents* wc = WaitForPickerReady(modal.get(), 1);
  ASSERT_TRUE(wc);

  // Add a second non-host tab while the picker modal is open.
  tabs::TabInterface* live_tab =
      AddTabWithTitle(browser(), "live.test", "Live Added Tab");
  ASSERT_TRUE(live_tab);
  tab_list->ActivateTab(host_tab->GetHandle());

  EXPECT_TRUE(WaitForAppCondition(wc, content::JsReplace(
                                          R"js(
                return root.querySelectorAll('.tab-row').length === 2 &&
                       Boolean(root.querySelector(`[data-tab-id="$1"]`));
              )js",
                                          live_tab->GetHandle().raw_value())));

  // Close `live_tab` and verify it disappears live from the picker.
  live_tab->Close();
  EXPECT_TRUE(WaitForAppCondition(
      wc, "return root.querySelectorAll('.tab-row').length === 1;"));

  // Toggle tab1 in the DOM, then click Cancel.
  ClickTabCheckbox(wc, tab1->GetHandle());
  EXPECT_FALSE(IsTabCheckboxChecked(wc, tab1->GetHandle()));
  ClickButton(wc, "cancelButton");

  EXPECT_TRUE(closed_future.Wait());
  EXPECT_TRUE(store.change_calls().empty());
  EXPECT_THAT(store.selected_handles(),
              testing::ElementsAre(tab1->GetHandle()));
}

IN_PROC_BROWSER_TEST_F(
    GlicTabPickerDialogBrowserTest,
    ExcludesExcludedIncognitoUnshareableTabsAndDirectTabNavigation) {
  tabs::TabInterface* host_tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(host_tab);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), MakePageUrl("gemini.google.com", "Gemini Tab 1")));

  tabs::TabInterface* second_web_tab =
      AddTabWithTitle(browser(), "gemini.google.com", "Gemini Tab 2");
  ASSERT_TRUE(second_web_tab);
  tabs::TabInterface* shareable_tab_1 =
      AddTabWithTitle(browser(), "docs.example.com", "Shareable Doc 1");
  ASSERT_TRUE(shareable_tab_1);
  tabs::TabInterface* shareable_tab_2 =
      AddTabWithTitle(browser(), "sheets.example.com", "Shareable Doc 2");
  ASSERT_TRUE(shareable_tab_2);

  // Open an Incognito browser window and verify its tabs are excluded and that
  // the tab picker modal/WebUI is disabled for off-the-record profiles.
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  tabs::TabInterface* incognito_tab =
      incognito_browser->GetActiveTabInterface();
  ASSERT_TRUE(incognito_tab);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      incognito_browser, MakePageUrl("secret.example.com", "Incognito Page")));
  EXPECT_FALSE(GlicTabPickerUIConfig().IsWebUIEnabled(
      incognito_tab->GetContents()->GetBrowserContext()));
  {
    FakeTabPickerStore incognito_store;
    base::test::TestFuture<void> unused_closed;
    EXPECT_EQ(
        ShowGlicTabPickerModal(*incognito_tab, incognito_store.CreateModel(),
                               {}, unused_closed.GetCallback()),
        nullptr);
  }

  TabListInterface* tab_list = TabListInterface::From(browser());
  ASSERT_TRUE(tab_list);
  int chrome_url_index = tab_list->GetTabCount();
  ASSERT_TRUE(AddTabAtIndexToBrowser(browser(), chrome_url_index,
                                     GURL("chrome://version/"),
                                     ui::PAGE_TRANSITION_LINK));
  tabs::TabInterface* unshareable_chrome_tab =
      tab_list->GetTab(chrome_url_index);
  ASSERT_TRUE(unshareable_chrome_tab);
  tab_list->ActivateTab(host_tab->GetHandle());

  FakeTabPickerStore store;
  // Pre-select the unshareable chrome://version tab with max = 2 so hidden
  // selection consumes 1 slot, leaving max_selectable_tabs = 1 for visible
  // tabs without inflating Share (N) or getting deselected on confirm.
  store.SetMaxSelectedTabs(2);
  store.SeedSelectedTabs({unshareable_chrome_tab->GetHandle()});

  base::test::TestFuture<void> closed_future;
  std::unique_ptr<GlicModal> modal = ShowGlicTabPickerModal(
      *host_tab, store.CreateModel(),
      {host_tab->GetHandle(), second_web_tab->GetHandle()},
      closed_future.GetCallback());
  ASSERT_TRUE(modal);

  content::WebContents* wc = WaitForPickerReady(modal.get(), 2);
  ASSERT_TRUE(wc);
  EXPECT_EQ(false, EvalAppJs(wc, content::JsReplace(
                                     "return Boolean(root.querySelector("
                                     "`[data-tab-id=\"$1\"]`));",
                                     incognito_tab->GetHandle().raw_value())));
  EXPECT_EQ(
      "Share",
      EvalAppJs(
          wc, "return root.getElementById('shareButton').textContent.trim();"));

  // Selecting `shareable_tab_1` fills the single remaining visible slot and
  // marks `shareable_tab_2` aria-disabled; clicking it must not select it.
  ClickTabCheckbox(wc, shareable_tab_1->GetHandle());
  EXPECT_TRUE(IsTabCheckboxChecked(wc, shareable_tab_1->GetHandle()));
  EXPECT_TRUE(IsTabCheckboxDisabled(wc, shareable_tab_2->GetHandle()));
  ClickTabCheckbox(wc, shareable_tab_2->GetHandle());
  EXPECT_FALSE(IsTabCheckboxChecked(wc, shareable_tab_2->GetHandle()));

  // Uncheck `shareable_tab_1` and confirm: `unshareable_chrome_tab` remains
  // untouched.
  ClickTabCheckbox(wc, shareable_tab_1->GetHandle());
  ClickButton(wc, "shareButton");
  EXPECT_TRUE(closed_future.Wait());
  modal.reset();
  EXPECT_THAT(store.selected_handles(),
              testing::ElementsAre(unshareable_chrome_tab->GetHandle()));

  // Reopen while `unshareable_chrome_tab` is still hidden, then navigate it to
  // an eligible URL while the modal is open: it must appear checked so clicking
  // Share does not silently unshare it.
  base::test::TestFuture<void> reopened_closed_future;
  modal = ShowGlicTabPickerModal(
      *host_tab, store.CreateModel(),
      {host_tab->GetHandle(), second_web_tab->GetHandle()},
      reopened_closed_future.GetCallback());
  ASSERT_TRUE(modal);
  wc = WaitForPickerReady(modal.get(), 2);
  ASSERT_TRUE(wc);

  ASSERT_TRUE(content::NavigateToURL(unshareable_chrome_tab->GetContents(),
                                     MakePageUrl("d.com", "Now Eligible")));
  EXPECT_TRUE(WaitForAppCondition(
      wc, content::JsReplace(
              R"js(
            const cb = root.querySelector(
                '[data-tab-id="' + $1 + '"] .tab-checkbox');
            return root.querySelectorAll('.tab-row').length === 3 &&
                   Boolean(cb && cb.checked) &&
                   root.getElementById('shareButton')?.textContent?.trim() ===
                       'Share (1)';
          )js",
              unshareable_chrome_tab->GetHandle().raw_value())));
  ClickButton(wc, "shareButton");
  EXPECT_TRUE(reopened_closed_future.Wait());
  modal.reset();
  EXPECT_THAT(store.selected_handles(),
              testing::ElementsAre(unshareable_chrome_tab->GetHandle()));

  // Navigating a regular browser tab directly to chrome://glic-tab-picker/
  // without a modal delegate must finish initializing with zero tabs, show the
  // default non-site privacy note, and handle Share/Cancel clicks safely.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(chrome::kChromeUIGlicTabPickerURL)));
  content::WebContents* direct_wc = host_tab->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(direct_wc));
  EXPECT_TRUE(WaitForAppCondition(direct_wc,
                                  R"js(
        const region = root.querySelector('.empty-state-region');
        return app.hasAttribute('initialized') &&
               root.querySelectorAll('.tab-row').length === 0 &&
               Boolean(region && !region.hidden &&
                       region.getAttribute('role') === 'status' &&
                       region.getAttribute('aria-live') === 'polite' &&
                       region.querySelector('.empty-state')) &&
               root.getElementById('privacyNote')?.textContent?.trim() ===
                   'Gemini only sees selected tabs' &&
               document.title === 'Share tabs with Gemini';
      )js"));
  ASSERT_EQ(true, EvalAppJs(direct_wc,
                            R"js(
                              const {BrowserProxyImpl} =
                                  await import('./browser_proxy.js');
                              root.getElementById('shareButton').click();
                              await app.updateComplete;
                              // Round-trip on the same PageHandler pipe so the
                              // fire-and-forget ConfirmSelection() IPC executes
                              // on the browser before navigation tears it down.
                              const {label} = await BrowserProxyImpl
                                  .getInstance().handler.getShareButtonLabel(1);
                              return root.getElementById('shareButton')
                                         .disabled && label.length > 0;
                            )js"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(chrome::kChromeUIGlicTabPickerURL)));
  ASSERT_TRUE(content::WaitForLoadStop(direct_wc));
  EXPECT_TRUE(WaitForAppCondition(direct_wc,
                                  "return app.hasAttribute('initialized');"));
  ASSERT_EQ(true, EvalAppJs(direct_wc,
                            R"js(
                              const {BrowserProxyImpl} =
                                  await import('./browser_proxy.js');
                              root.getElementById('cancelButton').click();
                              await app.updateComplete;
                              const {label} = await BrowserProxyImpl
                                  .getInstance().handler.getShareButtonLabel(1);
                              return root.getElementById('cancelButton')
                                         .disabled && label.length > 0;
                            )js"));
}

IN_PROC_BROWSER_TEST_F(
    GlicTabPickerDialogBrowserTest,
    MaxSelectableTabsDisablesExtraRowsAndPreservesUserTogglesOnLiveUpdate) {
  tabs::TabInterface* host_tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(host_tab);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), MakePageUrl("gemini.google.com", "Gemini App")));

  tabs::TabInterface* tab1 = AddTabWithTitle(browser(), "one.test", "Tab One");
  ASSERT_TRUE(tab1);
  tabs::TabInterface* tab2 = AddTabWithTitle(browser(), "two.test", "Tab Two");
  ASSERT_TRUE(tab2);
  tabs::TabInterface* tab3 =
      AddTabWithTitle(browser(), "three.test", "Tab Three");
  ASSERT_TRUE(tab3);
  TabListInterface::From(browser())->ActivateTab(host_tab->GetHandle());

  FakeTabPickerStore store;
  store.SetMaxSelectedTabs(2);
  store.SeedSelectedTabs({tab1->GetHandle()});

  base::test::TestFuture<void> closed_future;
  std::unique_ptr<GlicModal> modal = ShowGlicTabPickerModal(
      *host_tab, store.CreateModel(), {host_tab->GetHandle()},
      closed_future.GetCallback());
  ASSERT_TRUE(modal);

  content::WebContents* wc = WaitForPickerReady(modal.get(), 3);
  ASSERT_TRUE(wc);

  // User unchecks tab1 and checks tab2 (1 selected of max 2).
  ClickTabCheckbox(wc, tab1->GetHandle());
  ClickTabCheckbox(wc, tab2->GetHandle());
  EXPECT_FALSE(IsTabCheckboxDisabled(wc, tab3->GetHandle()));

  // Background selection of tab3 fires OnSharedTabsUpdated: user's unsaved
  // uncheck of tab1 and check of tab2 are preserved while tab3 fills the 2nd
  // slot, and tab1's checkbox becomes aria-disabled because 2/2 slots are now
  // selected.
  store.SelectExternal(tab3->GetHandle());

  EXPECT_TRUE(WaitForAppCondition(
      wc, content::JsReplace(
              R"js(
                const cb1 = root.querySelector(
                    `[data-tab-id="$1"] .tab-checkbox`);
                const cb2 = root.querySelector(
                    `[data-tab-id="$2"] .tab-checkbox`);
                const cb3 = root.querySelector(
                    `[data-tab-id="$3"] .tab-checkbox`);
                return Boolean(cb1 && cb2 && cb3) &&
                       !cb1.checked &&
                       cb1.getAttribute('aria-disabled') === 'true' &&
                       cb2.checked &&
                       cb3.checked;
              )js",
              tab1->GetHandle().raw_value(), tab2->GetHandle().raw_value(),
              tab3->GetHandle().raw_value())));

  // External deselection of tab3 frees the 2nd slot and re-enables tab1.
  store.DeselectExternal(tab3->GetHandle());
  EXPECT_TRUE(WaitForAppCondition(
      wc, content::JsReplace(
              R"js(
                const cb1 = root.querySelector(
                    `[data-tab-id="$1"] .tab-checkbox`);
                const cb3 = root.querySelector(
                    `[data-tab-id="$2"] .tab-checkbox`);
                return Boolean(cb1 && cb3) &&
                       cb1.getAttribute('aria-disabled') === 'false' &&
                       !cb3.checked;
              )js",
              tab1->GetHandle().raw_value(), tab3->GetHandle().raw_value())));

  modal->Close();
  EXPECT_TRUE(closed_future.Wait());
}

IN_PROC_BROWSER_TEST_F(
    GlicTabPickerDialogBrowserTest,
    DestroyedBackingStoreAndReentrantModalResetInOnClosedAreSafe) {
  tabs::TabInterface* host_tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(host_tab);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), MakePageUrl("gemini.google.com", "Gemini App")));

  tabs::TabInterface* tab1 = AddTabWithTitle(browser(), "one.test", "Tab One");
  ASSERT_TRUE(tab1);
  TabListInterface::From(browser())->ActivateTab(host_tab->GetHandle());

  auto store = std::make_unique<FakeTabPickerStore>();
  base::test::TestFuture<void> closed_future;
  std::unique_ptr<GlicModal> modal;
  modal = ShowGlicTabPickerModal(*host_tab, store->CreateModel(),
                                 {host_tab->GetHandle()},
                                 base::BindOnce(
                                     [](std::unique_ptr<GlicModal>* modal_slot,
                                        base::OnceClosure quit_closure) {
                                       modal_slot->reset();
                                       std::move(quit_closure).Run();
                                     },
                                     &modal, closed_future.GetCallback()));
  ASSERT_TRUE(modal);

  content::WebContents* wc = WaitForPickerReady(modal.get(), 1);
  ASSERT_TRUE(wc);

  // Destroy the backing store while the modal is still open, then click Share
  // to verify WeakPtr safety and re-entrant `modal.reset()` inside `on_closed`.
  store.reset();
  ClickButton(wc, "shareButton");

  EXPECT_TRUE(closed_future.Wait());
  EXPECT_FALSE(modal);
}

IN_PROC_BROWSER_TEST_F(GlicTabPickerDialogBrowserTest,
                       ClosesOnHostNavigationAndRespectsGlicProfileEnabling) {
  tabs::TabInterface* host_tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(host_tab);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), MakePageUrl("app.example.com", "App Host")));
  tabs::TabInterface* other_tab =
      AddTabWithTitle(browser(), "one.test", "Tab One");
  ASSERT_TRUE(other_tab);
  TabListInterface::From(browser())->ActivateTab(host_tab->GetHandle());

  FakeTabPickerStore store;
  base::test::TestFuture<void> closed_future;
  std::unique_ptr<GlicModal> modal = ShowGlicTabPickerModal(
      *host_tab, store.CreateModel(), {host_tab->GetHandle()},
      closed_future.GetCallback());
  ASSERT_TRUE(modal);

  content::WebContents* wc = WaitForPickerReady(modal.get(), 1);
  ASSERT_TRUE(wc);
  EXPECT_EQ("Site only sees selected tabs",
            EvalAppJs(wc,
                      "return root.getElementById('privacyNote')"
                      ".textContent.trim();"));
  EXPECT_EQ(true, EvalAppJs(wc,
                            "return document.title === "
                            "root.getElementById('dialogTitle')"
                            ".textContent.trim();"));

  // Navigating `host_tab` cross-origin within the same eTLD+1 site (e.g.
  // `app.example.com` -> `docs.example.com`) must also close the open consent
  // modal so the heading never names a previous host.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), MakePageUrl("docs.example.com", "Docs Host")));
  EXPECT_TRUE(closed_future.Wait());
  modal.reset();

  // Cross-site navigation must also close a reopened modal.
  base::test::TestFuture<void> cross_site_closed_future;
  modal = ShowGlicTabPickerModal(*host_tab, store.CreateModel(),
                                 {host_tab->GetHandle()},
                                 cross_site_closed_future.GetCallback());
  ASSERT_TRUE(modal);
  ASSERT_TRUE(WaitForPickerReady(modal.get(), 1));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), MakePageUrl("other-origin.test", "Other Site")));
  EXPECT_TRUE(cross_site_closed_future.Wait());
  modal.reset();

  // Disabling Glic for the profile disables the WebUI and rejects opening the
  // picker modal.
  GlicTestEnvironment::GetService(GetProfile())
      ->SetModelExecutionCapability(false);
  ASSERT_FALSE(GlicEnabling::IsEnabledForProfile(GetProfile()));
  EXPECT_FALSE(GlicTabPickerUIConfig().IsWebUIEnabled(GetProfile()));
  base::test::TestFuture<void> rejected_closed_future;
  EXPECT_EQ(ShowGlicTabPickerModal(*host_tab, store.CreateModel(),
                                   {host_tab->GetHandle()},
                                   rejected_closed_future.GetCallback()),
            nullptr);
}

IN_PROC_BROWSER_TEST_F(GlicTabPickerDialogBrowserTest,
                       EnterpriseScreenshotPolicySuppressesPreviewThumbnail) {
  tabs::TabInterface* host_tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(host_tab);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), MakePageUrl("gemini.google.com", "Gemini App")));

  tabs::TabInterface* blocked_tab =
      AddTabWithTitle(browser(), "blocked.test", "Blocked Tab");
  ASSERT_TRUE(blocked_tab);
  tabs::TabInterface* allowed_tab =
      AddTabWithTitle(browser(), "allowed.test", "Allowed Tab");
  ASSERT_TRUE(allowed_tab);
  TabListInterface::From(browser())->ActivateTab(host_tab->GetHandle());

  // Seed cached thumbnails for both tabs so the only difference is the
  // Data Controls screenshot restriction on `blocked.test`.
  for (tabs::TabInterface* tab : {blocked_tab, allowed_tab}) {
    ThumbnailTabHelper* helper = ThumbnailTabHelper::From(tab);
    ASSERT_TRUE(helper);
    SkBitmap bitmap;
    bitmap.allocN32Pixels(64, 40);
    bitmap.eraseColor(SK_ColorBLUE);
    helper->thumbnail()->AssignSkBitmap(bitmap, /*frame_id=*/std::nullopt);
  }

  {
    ScopedListPrefUpdate list(GetProfile()->GetPrefs(),
                              data_controls::kDataControlsRulesPref);
    list->Append(base::test::ParseJsonDict(R"({
      "name": "block-screenshots-for-blocked-test",
      "sources": { "urls": ["blocked.test"] },
      "restrictions": [{
        "class": "SCREENSHOT",
        "level": "BLOCK"
      }]
    })"));
  }

  FakeTabPickerStore store;
  base::test::TestFuture<void> closed_future;
  std::unique_ptr<GlicModal> modal = ShowGlicTabPickerModal(
      *host_tab, store.CreateModel(), {host_tab->GetHandle()},
      closed_future.GetCallback());
  ASSERT_TRUE(modal);

  content::WebContents* wc = WaitForPickerReady(modal.get(), 2);
  ASSERT_TRUE(wc);

  // Focusing the allowed tab renders its thumbnail preview image.
  ASSERT_EQ(true, EvalAppJs(wc, content::JsReplace(
                                    R"js(
                                const row = root.querySelector(
                                    `[data-tab-id="$1"]`);
                                row.dispatchEvent(new PointerEvent(
                                    'pointerenter', {bubbles: true}));
                                return true;
                              )js",
                                    allowed_tab->GetHandle().raw_value())));
  EXPECT_TRUE(WaitForAppCondition(
      wc,
      "return Boolean(root.getElementById('previewImage')?.src"
      "?.startsWith('blob:'));"));
  EXPECT_TRUE(WaitForDecodedPreviewImage(wc));

  // Moving preview to the enterprise-blocked tab must receive an explicit
  // null thumbnail response from the browser and render the placeholder
  // instead of exposing a screenshot.
  ASSERT_EQ(true, EvalAppJs(wc, content::JsReplace(
                                    R"js(
                                const {BrowserProxyImpl} =
                                    await import('./browser_proxy.js');
                                const router = BrowserProxyImpl.getInstance()
                                    .callbackRouter;
                                const blockedId = $1;
                                const thumbnailResponse = new Promise(
                                    (resolve) => {
                                      const listenerId = router
                                          .onTabThumbnailUpdated.addListener(
                                              (tabId, jpegData) => {
                                                if (tabId === blockedId) {
                                                  router.removeListener(
                                                      listenerId);
                                                  resolve(jpegData === null);
                                                }
                                              });
                                    });
                                const row = root.querySelector(
                                    '[data-tab-id="' + blockedId + '"]');
                                row.dispatchEvent(new PointerEvent(
                                    'pointerenter', {bubbles: true}));
                                return await thumbnailResponse;
                              )js",
                                    blocked_tab->GetHandle().raw_value())));
  EXPECT_TRUE(WaitForAppCondition(
      wc,
      "return !root.getElementById('previewImage') && "
      "Boolean(root.getElementById('previewPlaceholder'));"));

  modal->Close();
  EXPECT_TRUE(closed_future.Wait());
}

class GlicTabPickerEligibilityBrowserTest
    : public GlicTabPickerDialogBrowserTest {
 private:
  // Installed before browser startup so every tab's
  // `PageContextEligibilityObserver` uses the test stub deterministically.
  ScopedPageContextEligibilityForTesting scoped_eligibility_;
};

IN_PROC_BROWSER_TEST_F(
    GlicTabPickerEligibilityBrowserTest,
    ExcludesDenylistAndIneligiblePageContextTabsAndUpdatesLive) {
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.SetCertHostnames({"gemini.google.com", "docs.google.com",
                                 "eligible.test", "blocked-denylist.test",
                                 "example.com", "ineligible.test"});
  https_server.RegisterRequestHandler(
      base::BindRepeating(&HandleTestPageRequest));
  ASSERT_TRUE(https_server.Start());

  tabs::TabInterface* host_tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(host_tab);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      https_server.GetURL("gemini.google.com", "/page?title=Gemini+App")));

  TabListInterface* tab_list = TabListInterface::From(browser());
  ASSERT_TRUE(tab_list);
  auto open_url = [&](const GURL& url) -> tabs::TabInterface* {
    const int idx = tab_list->GetTabCount();
    if (!AddTabAtIndexToBrowser(browser(), idx, url,
                                ui::PAGE_TRANSITION_LINK)) {
      return nullptr;
    }
    return tab_list->GetTab(idx);
  };

  // Eligible control tabs.
  tabs::TabInterface* allowed_docs_tab = open_url(https_server.GetURL(
      "docs.google.com", "/document/d/123/edit?title=Allowed+Doc"));
  ASSERT_TRUE(allowed_docs_tab);
  tabs::TabInterface* dynamic_tab = open_url(
      https_server.GetURL("eligible.test", "/page?title=Initially+Eligible"));
  ASSERT_TRUE(dynamic_tab);

  // Blocked by `disable_context_sharing_list` feature parameter.
  tabs::TabInterface* denylist_tab = open_url(https_server.GetURL(
      "blocked-denylist.test", "/page?title=Denylisted+Host"));
  ASSERT_TRUE(denylist_tab);
  ASSERT_TRUE(open_url(https_server.GetURL(
      "example.com", "/secret-denied/report?title=Denylisted+Path")));

  // Blocked by `PageContextEligibilityHelper::IsPageContextEligible() ==
  // kNotEligible`. Activate briefly so the tab helper resolves eligibility.
  tabs::TabInterface* ineligible_tab = open_url(
      https_server.GetURL("ineligible.test", "/page?title=Ineligible+Tab"));
  ASSERT_TRUE(ineligible_tab);
  tab_list->ActivateTab(ineligible_tab->GetHandle());
  auto* ineligible_helper =
      tabs::PageContextEligibilityHelper::From(ineligible_tab);
  ASSERT_TRUE(ineligible_helper);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return ineligible_helper->IsPageContextEligible() ==
           optimization_guide::PageContextEligibilityStatus::kNotEligible;
  }));

  tab_list->ActivateTab(host_tab->GetHandle());

  // Seed a cached thumbnail on `dynamic_tab` and pre-pin `ineligible_tab`
  // (simulating an earlier-pinned tab that became ineligible) with
  // `max_pinned = 2` so we verify:
  // 1) `ineligible_tab` does NOT steal a `max_selectable_tabs` slot.
  // 2) Hovering `dynamic_tab` shows its preview, and navigating `dynamic_tab`
  //    to `ineligible.test` asynchronously removes the row AND clears the stale
  //    preview thumbnail via `OnTabEligibilityChanged`!
  // 3) Clicking Share unpins the stale `ineligible_tab` cleanly.
  ThumbnailTabHelper* dynamic_thumb_helper =
      ThumbnailTabHelper::From(dynamic_tab);
  ASSERT_TRUE(dynamic_thumb_helper);
  ASSERT_TRUE(dynamic_thumb_helper->thumbnail());
  SkBitmap bitmap;
  bitmap.allocN32Pixels(160, 100);
  bitmap.eraseColor(SK_ColorGREEN);
  dynamic_thumb_helper->thumbnail()->AssignSkBitmap(bitmap);

  FakeTabPickerStore store;
  store.SetMaxSelectedTabs(2);
  store.SeedSelectedTabs({ineligible_tab->GetHandle()});

  base::test::TestFuture<void> closed_future;
  std::unique_ptr<GlicModal> modal = ShowGlicTabPickerModal(
      *host_tab, store.CreateModel(), {host_tab->GetHandle()},
      closed_future.GetCallback());
  ASSERT_TRUE(modal);

  // Only the 2 eligible tabs (`allowed_docs_tab` and `dynamic_tab`) appear!
  content::WebContents* wc = WaitForPickerReady(modal.get(), 2);
  ASSERT_TRUE(wc);
  EXPECT_EQ(true,
            EvalAppJs(wc, content::JsReplace(
                              "return Boolean(root.querySelector("
                              "`[data-tab-id=\"$1\"]`));",
                              allowed_docs_tab->GetHandle().raw_value())));
  EXPECT_EQ(true, EvalAppJs(wc, content::JsReplace(
                                    "return Boolean(root.querySelector("
                                    "`[data-tab-id=\"$1\"]`));",
                                    dynamic_tab->GetHandle().raw_value())));

  // Both eligible tabs can be checked simultaneously (`max_selectable_tabs` is
  // 2, NOT reduced to 1 by the ineligible pre-pinned `ineligible_tab`).
  ClickTabCheckbox(wc, allowed_docs_tab->GetHandle());
  ClickTabCheckbox(wc, dynamic_tab->GetHandle());
  EXPECT_TRUE(IsTabCheckboxChecked(wc, allowed_docs_tab->GetHandle()));
  EXPECT_TRUE(IsTabCheckboxChecked(wc, dynamic_tab->GetHandle()));

  // Hover `dynamic_tab` so its thumbnail preview is displayed.
  EXPECT_EQ(true, EvalAppJs(wc, content::JsReplace(
                                    R"js(
                                const row = root.querySelector(
                                    `[data-tab-id="$1"]`);
                                row.dispatchEvent(new Event('pointerenter'));
                                await app.updateComplete;
                                return true;
                              )js",
                                    dynamic_tab->GetHandle().raw_value())));
  EXPECT_TRUE(WaitForAppCondition(wc,
                                  R"js(
        const img = root.getElementById('previewImage');
        return Boolean(img && img.src.startsWith('blob:'));
      )js"));
  EXPECT_TRUE(WaitForDecodedPreviewImage(wc));

  // Navigate `dynamic_tab` to `ineligible.test` while the modal is open: async
  // `PageContextEligibilityHelper` (`OnTabEligibilityChanged`) removes
  // `dynamic_tab` AND switches the preview away from `"Initially Eligible"` to
  // the remaining `"Allowed Doc"`!
  EXPECT_EQ(
      "Initially Eligible",
      EvalAppJs(
          wc,
          "return root.querySelector('.preview-caption-title')?.textContent"
          "?.trim() ?? '';"));
  // Record `onTabThumbnailUpdated` notifications so we verify
  // `PushWindowsUpdate()` explicitly cancels and clears `dynamic_tab`'s
  // thumbnail (`null`) when it becomes ineligible.
  EXPECT_EQ(true, EvalAppJs(wc, R"js(
    const {BrowserProxyImpl} = await import('/browser_proxy.js');
    window.__thumbUpdates = [];
    BrowserProxyImpl.getInstance().callbackRouter.onTabThumbnailUpdated
        .addListener((tabId, jpegData) => {
          window.__thumbUpdates.push({tabId, hasData: Boolean(jpegData)});
        });
    return true;
  )js"));

  ASSERT_TRUE(content::NavigateToURLFromRenderer(
      dynamic_tab->GetContents(),
      https_server.GetURL("ineligible.test", "/page?title=Now+Ineligible")));
  EXPECT_TRUE(WaitForAppCondition(wc,
                                  R"js(
        return root.querySelectorAll('.tab-row').length === 1 &&
               root.querySelector('.preview-caption-title')?.textContent
                   ?.trim() === 'Allowed Doc';
      )js"));
  EXPECT_EQ(true, EvalAppJs(wc, content::JsReplace(
                                    R"js(
                                return window.__thumbUpdates.some(
                                    u => u.tabId === $1 && !u.hasData);
                              )js",
                                    dynamic_tab->GetHandle().raw_value())));

  ClickButton(wc, "shareButton");
  EXPECT_TRUE(closed_future.Wait());
  modal.reset();

  // ConfirmSelection selected `allowed_docs_tab` AND evicted the stale
  // `ineligible_tab`!
  EXPECT_THAT(store.selected_handles(),
              testing::ElementsAre(allowed_docs_tab->GetHandle()));
}
}  // namespace
}  // namespace glic
