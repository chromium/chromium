// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/task_manager/providers/render_process_host_task_provider.h"

#include <memory>
#include <optional>
#include <set>
#include <string>

#include "base/functional/bind.h"
#include "base/i18n/rtl.h"
#include "base/memory/raw_ptr.h"
#include "base/test/icu_test_util.h"
#include "components/strings/grit/components_strings.h"
#include "components/task_manager/task_manager_observer.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/test_browser_context.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

namespace task_manager {

namespace {

constexpr char16_t kEmbedderTitle[] = u"Embedder renderer";

}  // namespace

class RenderProcessHostTaskProviderTest : public testing::Test,
                                          public TaskProviderObserver {
 public:
  RenderProcessHostTaskProviderTest() = default;
  ~RenderProcessHostTaskProviderTest() override = default;

  // task_manager::TaskProviderObserver:
  void TaskAdded(Task* task) override {
    bool inserted = provided_tasks_.insert(task).second;
    CHECK(inserted);
  }

  void TaskRemoved(Task* task) override {
    size_t removed = provided_tasks_.erase(task);
    CHECK_EQ(removed, 1u);
  }

 protected:
  // Returns the provided task of `host`, or nullptr.
  Task* FindTask(content::RenderProcessHost& host) {
    for (Task* task : provided_tasks_) {
      if (task->GetChildProcessUniqueID() == host.GetID()) {
        return task;
      }
    }
    return nullptr;
  }

  // Stops `provider`. StopUpdating() deletes the tasks without notifying
  // TaskRemoved(), so forget them first.
  void StopProvider(RenderProcessHostTaskProvider& provider) {
    provided_tasks_.clear();
    provider.ClearObserver();
  }

  // Returns a callback that gives `embedder_host` the embedder title.
  RenderProcessHostTaskProvider::EmbedderTitleCallback EmbedderTitleCallbackFor(
      content::RenderProcessHost& embedder_host) {
    return base::BindRepeating(
        [](content::ChildProcessId embedder_host_id,
           content::RenderProcessHost& host) -> std::optional<std::u16string> {
          if (host.GetID() != embedder_host_id) {
            return std::nullopt;
          }
          return kEmbedderTitle;
        },
        embedder_host.GetID());
  }

  content::BrowserTaskEnvironment task_environment_;
  content::TestBrowserContext browser_context_;
  content::MockRenderProcessHost embedder_host_{&browser_context_};
  content::MockRenderProcessHost other_host_{&browser_context_};

 private:
  std::set<raw_ptr<Task>> provided_tasks_;
};

// A renderer the embedder gives a title gets that title; any other renderer is
// shown as an unknown renderer.
TEST_F(RenderProcessHostTaskProviderTest, EmbedderTitle) {
  RenderProcessHostTaskProvider provider(
      EmbedderTitleCallbackFor(embedder_host_));
  provider.SetObserver(this);
  provider.OnRenderProcessLaunched(&embedder_host_);
  provider.OnRenderProcessLaunched(&other_host_);

  Task* embedder_task = FindTask(embedder_host_);
  ASSERT_TRUE(embedder_task);
  EXPECT_EQ(kEmbedderTitle, embedder_task->title());
  EXPECT_EQ(Task::RENDERER, embedder_task->GetType());
  EXPECT_EQ(Task::SubType::kUnknownRenderer, embedder_task->GetSubType());

  Task* other_task = FindTask(other_host_);
  ASSERT_TRUE(other_task);
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_TASK_MANAGER_UNKNOWN_RENDERER_PREFIX),
            other_task->title());
  EXPECT_EQ(Task::SubType::kUnknownRenderer, other_task->GetSubType());

  StopProvider(provider);
}

// The embedder title is used as is, also in an RTL UI locale, where other
// child process titles get bidi marks.
TEST_F(RenderProcessHostTaskProviderTest, EmbedderTitleInRtlLocale) {
  base::test::ScopedRestoreICUDefaultLocale rtl_locale("he");
  ASSERT_TRUE(base::i18n::IsRTL());

  RenderProcessHostTaskProvider provider(
      EmbedderTitleCallbackFor(embedder_host_));
  provider.SetObserver(this);
  provider.OnRenderProcessLaunched(&embedder_host_);

  Task* embedder_task = FindTask(embedder_host_);
  ASSERT_TRUE(embedder_task);
  EXPECT_EQ(kEmbedderTitle, embedder_task->title());

  StopProvider(provider);
}

// Without an embedder title callback, every renderer is an unknown renderer.
TEST_F(RenderProcessHostTaskProviderTest, NoEmbedderTitleCallback) {
  RenderProcessHostTaskProvider provider;
  provider.SetObserver(this);
  provider.OnRenderProcessLaunched(&embedder_host_);

  Task* task = FindTask(embedder_host_);
  ASSERT_TRUE(task);
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_TASK_MANAGER_UNKNOWN_RENDERER_PREFIX),
            task->title());
  EXPECT_EQ(Task::SubType::kUnknownRenderer, task->GetSubType());

  StopProvider(provider);
}

}  // namespace task_manager
