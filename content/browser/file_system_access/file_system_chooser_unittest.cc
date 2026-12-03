// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/file_system_access/file_system_chooser.h"

#include <algorithm>
#include <string>

#include "base/files/file_path.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/test_future.h"
#include "content/browser/file_system_access/file_system_chooser.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/file_system_chooser_test_helpers.h"
#include "content/public/test/web_contents_tester.h"
#include "content/test/test_render_view_host.h"
#include "testing/gmock/include/gmock/gmock-matchers.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_error.mojom.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "ui/shell_dialogs/select_file_dialog_factory.h"
#include "ui/shell_dialogs/select_file_policy.h"
#include "ui/shell_dialogs/selected_file_info.h"

namespace content {

class FileSystemChooserTest : public RenderViewHostImplTestHarness {
 public:
  void SetUp() override {
    RenderViewHostImplTestHarness::SetUp();
    web_contents_ = CreateTestWebContents(GetBrowserContext());
    web_contents_->GetPrimaryMainFrame()->GetView()->SetBounds(
        gfx::Rect(0, 0, 800, 600));
  }

  void TearDown() override {
    web_contents_.reset();
    RenderViewHostImplTestHarness::TearDown();
  }

  WebContents* web_contents() { return web_contents_.get(); }

  std::vector<PathInfo> SyncShowDialog(
      std::vector<blink::mojom::ChooseFileSystemEntryAcceptsOptionPtr> accepts,
      bool include_accepts_all,
      base::FilePath default_directory = base::FilePath(),
      base::FilePath suggested_name = base::FilePath()) {
    base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                           std::vector<PathInfo>>
        future;
    FileSystemChooser::CreateAndShow(
        web_contents()->GetPrimaryMainFrame(),
        FileSystemChooser::Options(ui::SelectFileDialog::SELECT_OPEN_FILE,
                                   blink::mojom::AcceptsTypesInfo::New(
                                       std::move(accepts), include_accepts_all),
                                   std::u16string(), default_directory,
                                   suggested_name),
        future.GetCallback(), FileSystemChooser::ScopedObjects());
    return std::get<1>(future.Take());
  }

 protected:
  std::unique_ptr<content::WebContents> CreateTestWebContents(
      content::BrowserContext* browser_context) {
    auto site_instance = content::SiteInstance::Create(browser_context);
    return content::WebContentsTester::CreateTestWebContents(
        browser_context, std::move(site_instance));
  }

  std::unique_ptr<content::WebContents> web_contents_;
  SelectFileDialogParams dialog_params_;
};

TEST_F(FileSystemChooserTest, EmptyAccepts) {
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<CancellingSelectFileDialogFactory>(&dialog_params_));
  SyncShowDialog({}, /*include_accepts_all=*/true);

  ASSERT_TRUE(dialog_params_.file_types);
  EXPECT_TRUE(dialog_params_.file_types->include_all_files);
  EXPECT_EQ(0u, dialog_params_.file_types->extensions.size());
  EXPECT_EQ(0u,
            dialog_params_.file_types->extension_description_overrides.size());
  EXPECT_EQ(0, dialog_params_.file_type_index);
#if BUILDFLAG(IS_ANDROID)
  EXPECT_EQ(0u, dialog_params_.accept_types.size());
#endif
}

TEST_F(FileSystemChooserTest, EmptyAcceptsIgnoresIncludeAcceptsAll) {
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<CancellingSelectFileDialogFactory>(&dialog_params_));
  SyncShowDialog({}, /*include_accepts_all=*/false);

  // Should still include_all_files, even though include_accepts_all was false.
  ASSERT_TRUE(dialog_params_.file_types);
  EXPECT_TRUE(dialog_params_.file_types->include_all_files);
  EXPECT_EQ(0u, dialog_params_.file_types->extensions.size());
  EXPECT_EQ(0u,
            dialog_params_.file_types->extension_description_overrides.size());
  EXPECT_EQ(0, dialog_params_.file_type_index);
#if BUILDFLAG(IS_ANDROID)
  EXPECT_EQ(0u, dialog_params_.accept_types.size());
#endif
}

TEST_F(FileSystemChooserTest, AcceptsMimeTypes) {
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<CancellingSelectFileDialogFactory>(&dialog_params_));
  std::vector<blink::mojom::ChooseFileSystemEntryAcceptsOptionPtr> accepts;
  accepts.emplace_back(blink::mojom::ChooseFileSystemEntryAcceptsOption::New(
      u"", std::vector<std::string>({"tExt/Plain"}),
      std::vector<std::string>({})));
  accepts.emplace_back(blink::mojom::ChooseFileSystemEntryAcceptsOption::New(
      u"Images", std::vector<std::string>({"image/*"}),
      std::vector<std::string>({})));
  SyncShowDialog(std::move(accepts),
                 /*include_accepts_all=*/true);

  ASSERT_TRUE(dialog_params_.file_types);
  EXPECT_TRUE(dialog_params_.file_types->include_all_files);
  ASSERT_EQ(2u, dialog_params_.file_types->extensions.size());
  EXPECT_EQ(1, dialog_params_.file_type_index);

  EXPECT_TRUE(std::ranges::contains(dialog_params_.file_types->extensions[0],
                                    FILE_PATH_LITERAL("text")));
  EXPECT_TRUE(std::ranges::contains(dialog_params_.file_types->extensions[0],
                                    FILE_PATH_LITERAL("txt")));

  EXPECT_TRUE(std::ranges::contains(dialog_params_.file_types->extensions[1],
                                    FILE_PATH_LITERAL("gif")));
  EXPECT_TRUE(std::ranges::contains(dialog_params_.file_types->extensions[1],
                                    FILE_PATH_LITERAL("jpg")));
  EXPECT_TRUE(std::ranges::contains(dialog_params_.file_types->extensions[1],
                                    FILE_PATH_LITERAL("jpeg")));
  EXPECT_TRUE(std::ranges::contains(dialog_params_.file_types->extensions[1],
                                    FILE_PATH_LITERAL("png")));
  EXPECT_TRUE(std::ranges::contains(dialog_params_.file_types->extensions[1],
                                    FILE_PATH_LITERAL("tiff")));

  ASSERT_EQ(2u,
            dialog_params_.file_types->extension_description_overrides.size());
  EXPECT_EQ(u"", dialog_params_.file_types->extension_description_overrides[0]);
  EXPECT_EQ(u"Images",
            dialog_params_.file_types->extension_description_overrides[1]);
#if BUILDFLAG(IS_ANDROID)
  EXPECT_THAT(dialog_params_.accept_types,
              testing::UnorderedElementsAre(u"image/*", u"tExt/Plain"));
#endif
}

TEST_F(FileSystemChooserTest, AcceptsExtensions) {
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<CancellingSelectFileDialogFactory>(&dialog_params_));
  std::vector<blink::mojom::ChooseFileSystemEntryAcceptsOptionPtr> accepts;
  accepts.emplace_back(blink::mojom::ChooseFileSystemEntryAcceptsOption::New(
      u"", std::vector<std::string>({}),
      std::vector<std::string>({"text", "js", "text"})));
  SyncShowDialog(std::move(accepts),
                 /*include_accepts_all=*/true);

  ASSERT_TRUE(dialog_params_.file_types);
  EXPECT_TRUE(dialog_params_.file_types->include_all_files);
  ASSERT_EQ(1u, dialog_params_.file_types->extensions.size());
  EXPECT_EQ(1, dialog_params_.file_type_index);

  ASSERT_EQ(2u, dialog_params_.file_types->extensions[0].size());
  EXPECT_EQ(dialog_params_.file_types->extensions[0][0],
            FILE_PATH_LITERAL("text"));
  EXPECT_EQ(dialog_params_.file_types->extensions[0][1],
            FILE_PATH_LITERAL("js"));

  ASSERT_EQ(1u,
            dialog_params_.file_types->extension_description_overrides.size());
  EXPECT_EQ(u"", dialog_params_.file_types->extension_description_overrides[0]);
#if BUILDFLAG(IS_ANDROID)
  EXPECT_THAT(dialog_params_.accept_types,
              testing::UnorderedElementsAre(u"text/plain", u"text/javascript"));
#endif
}

TEST_F(FileSystemChooserTest, AcceptsExtensionsAndMimeTypes) {
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<CancellingSelectFileDialogFactory>(&dialog_params_));
  std::vector<blink::mojom::ChooseFileSystemEntryAcceptsOptionPtr> accepts;
  accepts.emplace_back(blink::mojom::ChooseFileSystemEntryAcceptsOption::New(
      u"", std::vector<std::string>({"image/*"}),
      std::vector<std::string>({"text", "jpg"})));
  SyncShowDialog(std::move(accepts),
                 /*include_accepts_all=*/false);

  ASSERT_TRUE(dialog_params_.file_types);
  EXPECT_FALSE(dialog_params_.file_types->include_all_files);
  ASSERT_EQ(1u, dialog_params_.file_types->extensions.size());
  EXPECT_EQ(1, dialog_params_.file_type_index);

  ASSERT_GE(dialog_params_.file_types->extensions[0].size(), 4u);
  EXPECT_EQ(dialog_params_.file_types->extensions[0][0],
            FILE_PATH_LITERAL("text"));
  EXPECT_EQ(dialog_params_.file_types->extensions[0][1],
            FILE_PATH_LITERAL("jpg"));
  EXPECT_TRUE(std::ranges::contains(dialog_params_.file_types->extensions[0],
                                    FILE_PATH_LITERAL("gif")));
  EXPECT_TRUE(std::ranges::contains(dialog_params_.file_types->extensions[0],
                                    FILE_PATH_LITERAL("jpeg")));
  EXPECT_EQ(1, std::ranges::count(dialog_params_.file_types->extensions[0],
                                  FILE_PATH_LITERAL("jpg")));

  ASSERT_EQ(1u,
            dialog_params_.file_types->extension_description_overrides.size());
  EXPECT_EQ(u"", dialog_params_.file_types->extension_description_overrides[0]);
#if BUILDFLAG(IS_ANDROID)
  EXPECT_THAT(
      dialog_params_.accept_types,
      testing::UnorderedElementsAre(u"image/*", u"text/plain", u"image/jpeg"));
#endif
}

TEST_F(FileSystemChooserTest, IgnoreShellIntegratedExtensions) {
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<CancellingSelectFileDialogFactory>(&dialog_params_));
  std::vector<blink::mojom::ChooseFileSystemEntryAcceptsOptionPtr> accepts;
  accepts.emplace_back(blink::mojom::ChooseFileSystemEntryAcceptsOption::New(
      u"", std::vector<std::string>({}),
      std::vector<std::string>(
          {"lnk", "foo.lnk", "foo.bar.local", "text", "local", "scf", "url"})));
  SyncShowDialog(std::move(accepts),
                 /*include_accepts_all=*/false);

  ASSERT_TRUE(dialog_params_.file_types);
  EXPECT_FALSE(dialog_params_.file_types->include_all_files);
  ASSERT_EQ(1u, dialog_params_.file_types->extensions.size());
  EXPECT_EQ(1, dialog_params_.file_type_index);

  ASSERT_EQ(1u, dialog_params_.file_types->extensions[0].size());
  EXPECT_EQ(dialog_params_.file_types->extensions[0][0],
            FILE_PATH_LITERAL("text"));

  ASSERT_EQ(1u,
            dialog_params_.file_types->extension_description_overrides.size());
  EXPECT_EQ(u"", dialog_params_.file_types->extension_description_overrides[0]);
#if BUILDFLAG(IS_ANDROID)
  EXPECT_THAT(dialog_params_.accept_types,
              testing::UnorderedElementsAre(u"text/plain"));
#endif
}

TEST_F(FileSystemChooserTest, LocalPath) {
  const base::FilePath local_path(FILE_PATH_LITERAL("/foo/bar"));
  ui::SelectedFileInfo selected_file(local_path, local_path);

  ScopedSelectFileDialogFactory dialog_factory(
      std::vector<ui::SelectedFileInfo>{selected_file});
  auto results = SyncShowDialog({},
                                /*include_accepts_all=*/true);
  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(results[0].type, PathType::kLocal);
  EXPECT_EQ(results[0].path, local_path);
}

TEST_F(FileSystemChooserTest, ExternalPath) {
  const base::FilePath local_path(FILE_PATH_LITERAL("/foo/bar"));
  const base::FilePath virtual_path(
      FILE_PATH_LITERAL("/some/virtual/path/filename"));
  ui::SelectedFileInfo selected_file(local_path, local_path);
  selected_file.virtual_path = virtual_path;

  ScopedSelectFileDialogFactory dialog_factory(
      std::vector<ui::SelectedFileInfo>{selected_file});
  auto results = SyncShowDialog({},
                                /*include_accepts_all=*/true);
  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(results[0].type, PathType::kExternal);
  EXPECT_EQ(results[0].path, virtual_path);
}

TEST_F(FileSystemChooserTest, DescriptionSanitization) {
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<CancellingSelectFileDialogFactory>(&dialog_params_));
  std::vector<blink::mojom::ChooseFileSystemEntryAcceptsOptionPtr> accepts;
  accepts.emplace_back(blink::mojom::ChooseFileSystemEntryAcceptsOption::New(
      u"Description        with \t      a  \r   lot   of  \n "
      u"                                 spaces",
      std::vector<std::string>({}), std::vector<std::string>({"txt"})));
  accepts.emplace_back(blink::mojom::ChooseFileSystemEntryAcceptsOption::New(
      u"Description that is very long and should be "
      u"truncated to 64 code points if it works",
      std::vector<std::string>({}), std::vector<std::string>({"js"})));
  accepts.emplace_back(blink::mojom::ChooseFileSystemEntryAcceptsOption::New(
      u"Unbalanced RTL \u202e section", std::vector<std::string>({}),
      std::vector<std::string>({"js"})));
  accepts.emplace_back(blink::mojom::ChooseFileSystemEntryAcceptsOption::New(
      u"Unbalanced RTL \u202e section in a otherwise "
      u"very long description that will be truncated",
      std::vector<std::string>({}), std::vector<std::string>({"js"})));
  SyncShowDialog(std::move(accepts),
                 /*include_accepts_all=*/false);

  ASSERT_TRUE(dialog_params_.file_types);
  ASSERT_EQ(4u,
            dialog_params_.file_types->extension_description_overrides.size());
  EXPECT_EQ(u"Description with a lot of spaces",
            dialog_params_.file_types->extension_description_overrides[0]);
  EXPECT_EQ(u"Description that is very long and should be truncated to 64 cod…",
            dialog_params_.file_types->extension_description_overrides[1]);
  EXPECT_EQ(u"Unbalanced RTL \u202e section\u202c",
            dialog_params_.file_types->extension_description_overrides[2]);
  EXPECT_EQ(
      u"Unbalanced RTL \u202e section in a "
      u"otherwise very long description t…\u202c",
      dialog_params_.file_types->extension_description_overrides[3]);
#if BUILDFLAG(IS_ANDROID)
  EXPECT_THAT(dialog_params_.accept_types,
              testing::UnorderedElementsAre(u"text/plain", u"text/javascript"));
#endif
}

TEST_F(FileSystemChooserTest, DialogCaller) {
  const GURL gurl("https://www.example.com");
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(gurl);

  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<CancellingSelectFileDialogFactory>(&dialog_params_));
  SyncShowDialog({}, /*include_accepts_all=*/true);

  ASSERT_TRUE(dialog_params_.caller.has_value());
  EXPECT_EQ(dialog_params_.caller.value(), gurl);
}

TEST_F(FileSystemChooserTest, DefaultPath) {
  base::FilePath default_dir = base::FilePath(FILE_PATH_LITERAL("default"))
                                   .Append(FILE_PATH_LITERAL("dir"));
  base::FilePath suggested_name(FILE_PATH_LITERAL("suggested.txt"));
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<CancellingSelectFileDialogFactory>(&dialog_params_));

  // Set only default-dir.
  SyncShowDialog({}, /*include_accepts_all=*/true, default_dir,
                 base::FilePath());
  // Should end with a separator, so we can detect that suggested name is empty.
  EXPECT_EQ(dialog_params_.default_path, default_dir.AsEndingWithSeparator());

  // Set default-dir and suggested-name.
  SyncShowDialog({}, /*include_accepts_all=*/true, default_dir,
                 base::FilePath(FILE_PATH_LITERAL("suggested.txt")));
  EXPECT_EQ(dialog_params_.default_path, default_dir.Append(suggested_name));

  // Set only suggested-name.
  SyncShowDialog({}, /*include_accepts_all=*/true, base::FilePath(),
                 base::FilePath(FILE_PATH_LITERAL("suggested.txt")));
  EXPECT_EQ(dialog_params_.default_path, suggested_name);
}

TEST_F(FileSystemChooserTest,
       OverlongExtensionDoesNotRevealShellIntegratedExtension) {
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<CancellingSelectFileDialogFactory>(&dialog_params_));

  SyncShowDialog({},
                 /*include_accepts_all=*/true, base::FilePath(),
                 base::FilePath(FILE_PATH_LITERAL(
                     "dangerous_extension.lnk.len10plus1234567")));

  EXPECT_EQ(dialog_params_.default_path,
            base::FilePath(FILE_PATH_LITERAL("dangerous_extension.download")));
}

TEST_F(FileSystemChooserTest,
       MultipleOverlongExtensionsDoNotRevealShellIntegratedExtension) {
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<CancellingSelectFileDialogFactory>(&dialog_params_));

  SyncShowDialog({},
                 /*include_accepts_all=*/true, base::FilePath(),
                 base::FilePath(FILE_PATH_LITERAL(
                     "dangerous_extension.lnk.len10plus1234567."
                     "len10plus7654321")));

  EXPECT_EQ(dialog_params_.default_path,
            base::FilePath(FILE_PATH_LITERAL("dangerous_extension.download")));
}

}  // namespace content
