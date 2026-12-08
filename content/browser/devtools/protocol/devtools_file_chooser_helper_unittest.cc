// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/devtools/protocol/devtools_file_chooser_helper.h"

#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "content/public/browser/file_select_listener.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#include "ui/shell_dialogs/select_file_dialog.h"

#if BUILDFLAG(IS_POSIX)
#include <sys/stat.h>
#endif

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include <string>
#endif

namespace content::protocol {

namespace {

class DevToolsFileChooserHelperTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
#if BUILDFLAG(IS_WIN)
    ASSERT_TRUE(temp_dir_.Set(base::MakeLongFilePath(temp_dir_.Take())));
#endif
    file1_ = CreateTestFile("file1.txt");
    file2_ = CreateTestFile("file2.txt");
    dir1_ = CreateTestDir("subdir1");
    dir2_ = CreateTestDir("subdir2");
    missing_ = temp_dir_.GetPath().AppendASCII("missing.txt");
  }

  base::FilePath CreateTestFile(std::string_view name) {
    base::FilePath path = temp_dir_.GetPath().AppendASCII(name);
    EXPECT_TRUE(base::WriteFile(path, "content"));
    return path;
  }

  base::FilePath CreateTestDir(std::string_view name) {
    base::FilePath path = temp_dir_.GetPath().AppendASCII(name);
    EXPECT_TRUE(base::CreateDirectory(path));
    return path;
  }

  std::optional<std::vector<base::FilePath>> Validate(
      ui::SelectFileDialog::Type type,
      std::vector<base::FilePath> paths) {
    base::test::TestFuture<std::optional<std::vector<base::FilePath>>> future;
    ValidateDevToolsFileChooserPaths(type, std::move(paths),
                                     future.GetCallback());
    return future.Take();
  }

  std::optional<std::vector<base::FilePath>> Enumerate(
      base::FilePath directory) {
    base::test::TestFuture<std::optional<std::vector<base::FilePath>>> future;
    EnumerateDevToolsFileChooserDirectory(std::move(directory),
                                          future.GetCallback());
    return future.Take();
  }

  base::test::TaskEnvironment task_environment_;
  base::ScopedTempDir temp_dir_;
  base::FilePath file1_;
  base::FilePath file2_;
  base::FilePath dir1_;
  base::FilePath dir2_;
  base::FilePath missing_;
};

constexpr std::string_view kNullCharacterError =
    "Paths must not contain null characters";
constexpr std::string_view kNotAbsoluteError = "Paths must be absolute";
constexpr std::string_view kRelativeComponentError =
    "Paths must not contain '.' or '..' components";

#if BUILDFLAG(IS_WIN)
constexpr std::string_view kColonError =
    "Paths must not contain ':' outside of the drive letter";
constexpr std::string_view kTrailingDotOrSpaceError =
    "Paths must not contain components that end with '.' or ' '";
constexpr std::string_view kNamespacePrefixError =
    R"(Paths must not start with '\\?\' or '\\.\')";
#endif

}  // namespace

TEST_F(DevToolsFileChooserHelperTest, ValidatesOpenAndMultiFileDialogs) {
  EXPECT_THAT(Validate(ui::SelectFileDialog::SELECT_OPEN_FILE, {file1_}),
              testing::Optional(testing::ElementsAre(file1_)));
  for (const auto& invalid : std::vector<std::vector<base::FilePath>>{
           {},
           {file1_, file2_},
           {missing_},
           {dir1_},
           {file1_.AsEndingWithSeparator()}}) {
    EXPECT_EQ(Validate(ui::SelectFileDialog::SELECT_OPEN_FILE, invalid),
              std::nullopt);
  }

  EXPECT_THAT(Validate(ui::SelectFileDialog::SELECT_OPEN_MULTI_FILE, {file1_}),
              testing::Optional(testing::ElementsAre(file1_)));
  EXPECT_THAT(
      Validate(ui::SelectFileDialog::SELECT_OPEN_MULTI_FILE, {file1_, file2_}),
      testing::Optional(testing::ElementsAre(file1_, file2_)));
  for (const auto& invalid : std::vector<std::vector<base::FilePath>>{
           {}, {file1_, missing_}, {file1_, dir1_}}) {
    EXPECT_EQ(Validate(ui::SelectFileDialog::SELECT_OPEN_MULTI_FILE, invalid),
              std::nullopt);
  }

  EXPECT_EQ(Validate(ui::SelectFileDialog::SELECT_NONE, {file1_}),
            std::nullopt);
}

TEST_F(DevToolsFileChooserHelperTest, ValidatesFolderAndSaveDialogs) {
  for (ui::SelectFileDialog::Type type :
       {ui::SelectFileDialog::SELECT_FOLDER,
        ui::SelectFileDialog::SELECT_UPLOAD_FOLDER,
        ui::SelectFileDialog::SELECT_EXISTING_FOLDER}) {
    SCOPED_TRACE(type);
    EXPECT_THAT(Validate(type, {dir1_}),
                testing::Optional(testing::ElementsAre(dir1_)));
    EXPECT_THAT(Validate(type, {dir1_.AsEndingWithSeparator()}),
                testing::Optional(testing::ElementsAre(dir1_)));
    EXPECT_EQ(Validate(type, {file1_}), std::nullopt);
    EXPECT_EQ(Validate(type, {dir1_, dir2_}), std::nullopt);
  }

  base::FilePath new_file = temp_dir_.GetPath().AppendASCII("new_save.txt");
  base::FilePath missing_parent =
      temp_dir_.GetPath().AppendASCII("no_such_dir").AppendASCII("save.txt");
  EXPECT_THAT(Validate(ui::SelectFileDialog::SELECT_SAVEAS_FILE, {new_file}),
              testing::Optional(testing::ElementsAre(new_file)));
  EXPECT_THAT(Validate(ui::SelectFileDialog::SELECT_SAVEAS_FILE, {file1_}),
              testing::Optional(testing::ElementsAre(file1_)));
  for (const auto& invalid : std::vector<std::vector<base::FilePath>>{
           {new_file.AsEndingWithSeparator()},
           {missing_parent},
           {dir1_},
           {file1_, new_file}}) {
    EXPECT_EQ(Validate(ui::SelectFileDialog::SELECT_SAVEAS_FILE, invalid),
              std::nullopt);
  }
}

#if BUILDFLAG(IS_WIN)
TEST_F(DevToolsFileChooserHelperTest, ExpandsShortNames) {
  const base::FilePath dir = CreateTestDir("directory with a long name");
  const base::FilePath file = dir.AppendASCII("file.txt");
  ASSERT_TRUE(base::WriteFile(file, "content"));

  constexpr DWORD kBufferSize = MAX_PATH;
  std::wstring short_dir_value(kBufferSize, L'\0');
  const DWORD short_dir_length = ::GetShortPathNameW(
      dir.value().c_str(), short_dir_value.data(), kBufferSize);
  ASSERT_GT(short_dir_length, 0u);
  ASSERT_LT(short_dir_length, kBufferSize);
  short_dir_value.resize(short_dir_length);
  const base::FilePath short_dir(short_dir_value);
  if (short_dir == dir) {
    GTEST_SKIP() << "8.3 short names are disabled on this volume";
  }

  EXPECT_THAT(Validate(ui::SelectFileDialog::SELECT_OPEN_FILE,
                       {short_dir.AppendASCII("file.txt")}),
              testing::Optional(testing::ElementsAre(file)));
  EXPECT_THAT(Validate(ui::SelectFileDialog::SELECT_FOLDER, {short_dir}),
              testing::Optional(testing::ElementsAre(dir)));
  EXPECT_THAT(
      Validate(ui::SelectFileDialog::SELECT_SAVEAS_FILE,
               {short_dir.AppendASCII("new.txt")}),
      testing::Optional(testing::ElementsAre(dir.AppendASCII("new.txt"))));
  EXPECT_EQ(Validate(ui::SelectFileDialog::SELECT_OPEN_FILE,
                     {short_dir.AppendASCII("missing.txt")}),
            std::nullopt);
  EXPECT_EQ(Validate(ui::SelectFileDialog::SELECT_SAVEAS_FILE,
                     {short_dir.AppendASCII("missing_dir").AppendASCII("a")}),
            std::nullopt);
}
#endif  // BUILDFLAG(IS_WIN)

TEST_F(DevToolsFileChooserHelperTest, EnumeratesDirectoryRecursively) {
  base::FilePath root = CreateTestDir("upload");
  base::FilePath nested = root.AppendASCII("nested");
  base::FilePath empty_subdir = root.AppendASCII("empty");
  ASSERT_TRUE(base::CreateDirectory(nested));
  ASSERT_TRUE(base::CreateDirectory(empty_subdir));

  base::FilePath file_a = root.AppendASCII("a.txt");
  base::FilePath file_b = nested.AppendASCII("b.txt");
  ASSERT_TRUE(base::WriteFile(file_a, "a"));
  ASSERT_TRUE(base::WriteFile(file_b, "b"));

  EXPECT_THAT(Enumerate(root),
              testing::Optional(testing::UnorderedElementsAre(file_a, file_b)));
  EXPECT_THAT(Enumerate(empty_subdir), testing::Optional(testing::IsEmpty()));
  EXPECT_EQ(Enumerate(missing_), std::nullopt);
}

#if BUILDFLAG(IS_POSIX)
TEST_F(DevToolsFileChooserHelperTest,
       SkipsSymlinksAndNonRegularFilesWhenEnumeratingDirectory) {
  base::FilePath root = CreateTestDir("upload_symlinks");
  base::FilePath outside_dir = CreateTestDir("outside_dir");
  base::FilePath outside_file = outside_dir.AppendASCII("secret.txt");
  ASSERT_TRUE(base::WriteFile(outside_file, "secret"));

  base::FilePath real_file = root.AppendASCII("real.txt");
  ASSERT_TRUE(base::WriteFile(real_file, "real"));
  ASSERT_TRUE(base::CreateSymbolicLink(outside_file,
                                       root.AppendASCII("file_link.txt")));
  ASSERT_TRUE(
      base::CreateSymbolicLink(outside_dir, root.AppendASCII("dir_link")));
  ASSERT_TRUE(base::CreateSymbolicLink(root.AppendASCII("does_not_exist"),
                                       root.AppendASCII("dangling_link")));
  base::FilePath fifo_path = root.AppendASCII("named_pipe");
  ASSERT_EQ(mkfifo(fifo_path.value().c_str(), 0600), 0);

  EXPECT_THAT(Enumerate(root),
              testing::Optional(testing::ElementsAre(real_file)));
}
#endif  // BUILDFLAG(IS_POSIX)

TEST(ParseDevToolsFileChooserPathTest, ParsesPath) {
  const struct {
    std::string_view input;
    base::FilePath::StringViewType expected;
  } kTestCases[] = {
#if BUILDFLAG(IS_WIN)
      {R"(C:\dir\file.txt)", LR"(C:\dir\file.txt)"},
      {R"(C:\dir\)", LR"(C:\dir\)"},
      {R"(\\server\share\file.txt)", LR"(\\server\share\file.txt)"},
      {R"(C:\dir\USERDA~1\file.txt)", LR"(C:\dir\USERDA~1\file.txt)"},
      {"C:/dir/file.txt", LR"(C:\dir\file.txt)"},
      {R"(C:\dir\\sub/\file.txt)", LR"(C:\dir\sub\file.txt)"},
      {"//server/share//file.txt", LR"(\\server\share\file.txt)"},
#else
      {"/dir/file.txt", "/dir/file.txt"},
      {"/dir/", "/dir/"},
      {"/dir./file.txt.", "/dir./file.txt."},
      {"/dir /file.txt ", "/dir /file.txt "},
      {"/dir/file.txt:stream", "/dir/file.txt:stream"},
      {"/dir/USERDA~1/file.txt", "/dir/USERDA~1/file.txt"},
      {"//dir/file.txt", "/dir/file.txt"},
      {"/dir//sub///file.txt", "/dir/sub/file.txt"},
#endif  // BUILDFLAG(IS_WIN)
  };
  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(testing::Message() << "input: " << test_case.input);
    EXPECT_THAT(ParseDevToolsFileChooserPath(test_case.input),
                base::test::ValueIs(base::FilePath(test_case.expected)));
  }
}

TEST(ParseDevToolsFileChooserPathTest, RejectsPath) {
  const struct {
    std::string_view input;
    std::string_view expected_error;
  } kTestCases[] = {
#if BUILDFLAG(IS_WIN)
      {R"(dir\file.txt)", kNotAbsoluteError},
      {R"(\dir\file.txt)", kNotAbsoluteError},
      {"C:file.txt", kNotAbsoluteError},
      {"", kNotAbsoluteError},
      {R"(C:\dir\..\file.txt)", kRelativeComponentError},
      {R"(C:\dir\.\file.txt)", kRelativeComponentError},
      {R"(C:\dir.\file.txt)", kTrailingDotOrSpaceError},
      {R"(C:\dir \file.txt)", kTrailingDotOrSpaceError},
      {R"(C:\dir\file.txt.)", kTrailingDotOrSpaceError},
      {R"(C:\dir\file.txt )", kTrailingDotOrSpaceError},
      {R"(C:\dir\file.txt:stream)", kColonError},
      {R"(C:\dir\file.txt::$DATA)", kColonError},
      {R"(C:\dir:stream\file.txt)", kColonError},
      {R"(\\?\C:\dir\file.txt)", kNamespacePrefixError},
      {R"(\\?\UNC\server\share\file.txt)", kNamespacePrefixError},
      {R"(\\?\Volume{01234567-89ab-cdef-0123-456789abcdef}\file.txt)",
       kNamespacePrefixError},
      {"//?/C:/dir/file.txt", kNamespacePrefixError},
      {R"(\\.\C:\dir\file.txt)", kNamespacePrefixError},
      {R"(\\.\pipe\name)", kNamespacePrefixError},
      {std::string_view("C:\\dir\\a\0b.txt", 14), kNullCharacterError},
#else
      {"dir/file.txt", kNotAbsoluteError},
      {"", kNotAbsoluteError},
      {"/dir/../file.txt", kRelativeComponentError},
      {"/dir/./file.txt", kRelativeComponentError},
      {"/..", kRelativeComponentError},
      {std::string_view("/dir/a\0b.txt", 12), kNullCharacterError},
#endif  // BUILDFLAG(IS_WIN)
  };
  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(testing::Message() << "input: " << test_case.input);
    EXPECT_THAT(ParseDevToolsFileChooserPath(test_case.input),
                base::test::ErrorIs(test_case.expected_error));
  }
}

namespace {

class RecordingFileSelectListener : public FileSelectListener {
 public:
  void FileSelected(std::vector<blink::mojom::FileChooserFileInfoPtr> files,
                    const base::FilePath& base_dir,
                    blink::mojom::FileChooserParams::Mode mode) override {
    selected_paths_.clear();
    for (const auto& file : files) {
      ASSERT_TRUE(file->is_native_file());
      selected_paths_.push_back(file->get_native_file()->file_path);
    }
    base_dir_ = base_dir;
    mode_ = mode;
    done_ = true;
    if (quit_closure_) {
      std::move(quit_closure_).Run();
    }
  }

  void FileSelectionCanceled() override {
    canceled_ = true;
    done_ = true;
    if (quit_closure_) {
      std::move(quit_closure_).Run();
    }
  }

  void Wait() {
    if (done_) {
      return;
    }
    base::RunLoop run_loop;
    quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  bool canceled() const { return canceled_; }
  const std::vector<base::FilePath>& selected_paths() const {
    return selected_paths_;
  }
  const base::FilePath& base_dir() const { return base_dir_; }
  blink::mojom::FileChooserParams::Mode mode() const { return mode_; }

 private:
  ~RecordingFileSelectListener() override = default;

  bool done_ = false;
  bool canceled_ = false;
  std::vector<base::FilePath> selected_paths_;
  base::FilePath base_dir_;
  blink::mojom::FileChooserParams::Mode mode_ =
      blink::mojom::FileChooserParams::Mode::kOpen;
  base::OnceClosure quit_closure_;
};

}  // namespace

TEST(DevToolsFileChooserModeMappingTest, MapsAllModes) {
  EXPECT_EQ(
      ToSelectFileDialogType(blink::mojom::FileChooserParams::Mode::kOpen),
      ui::SelectFileDialog::SELECT_OPEN_FILE);
  EXPECT_EQ(ToSelectFileDialogType(
                blink::mojom::FileChooserParams::Mode::kOpenMultiple),
            ui::SelectFileDialog::SELECT_OPEN_MULTI_FILE);
  EXPECT_EQ(ToSelectFileDialogType(
                blink::mojom::FileChooserParams::Mode::kUploadFolder),
            ui::SelectFileDialog::SELECT_UPLOAD_FOLDER);
  EXPECT_EQ(ToSelectFileDialogType(
                blink::mojom::FileChooserParams::Mode::kOpenDirectory),
            ui::SelectFileDialog::SELECT_FOLDER);
  EXPECT_EQ(
      ToSelectFileDialogType(blink::mojom::FileChooserParams::Mode::kSave),
      ui::SelectFileDialog::SELECT_SAVEAS_FILE);
}

TEST_F(DevToolsFileChooserHelperTest, DeliversResultToFileSelectListener) {
  {
    auto listener = base::MakeRefCounted<RecordingFileSelectListener>();
    OnDevToolsFileChooserResultForListener(
        listener, blink::mojom::FileChooserParams::Mode::kOpen, std::nullopt);
    EXPECT_TRUE(listener->canceled());
  }
  {
    auto listener = base::MakeRefCounted<RecordingFileSelectListener>();
    OnDevToolsFileChooserResultForListener(
        listener, blink::mojom::FileChooserParams::Mode::kOpen,
        std::vector<base::FilePath>{});
    EXPECT_TRUE(listener->canceled());
  }
  {
    auto listener = base::MakeRefCounted<RecordingFileSelectListener>();
    OnDevToolsFileChooserResultForListener(
        listener, blink::mojom::FileChooserParams::Mode::kOpenMultiple,
        std::vector<base::FilePath>{file1_, file2_});
    EXPECT_FALSE(listener->canceled());
    EXPECT_THAT(listener->selected_paths(),
                testing::ElementsAre(file1_, file2_));
    EXPECT_TRUE(listener->base_dir().empty());
    EXPECT_EQ(listener->mode(),
              blink::mojom::FileChooserParams::Mode::kOpenMultiple);
  }
  {
    base::FilePath upload_dir = CreateTestDir("listener_upload");
    base::FilePath nested_file = upload_dir.AppendASCII("nested.txt");
    ASSERT_TRUE(base::WriteFile(nested_file, "data"));

    auto listener = base::MakeRefCounted<RecordingFileSelectListener>();
    OnDevToolsFileChooserResultForListener(
        listener, blink::mojom::FileChooserParams::Mode::kUploadFolder,
        std::vector<base::FilePath>{upload_dir});
    listener->Wait();
    EXPECT_FALSE(listener->canceled());
    EXPECT_THAT(listener->selected_paths(), testing::ElementsAre(nested_file));
    EXPECT_EQ(listener->base_dir(), upload_dir);
    EXPECT_EQ(listener->mode(),
              blink::mojom::FileChooserParams::Mode::kUploadFolder);
  }
  {
    auto listener = base::MakeRefCounted<RecordingFileSelectListener>();
    OnDevToolsFileChooserResultForListener(
        listener, blink::mojom::FileChooserParams::Mode::kUploadFolder,
        std::vector<base::FilePath>{missing_});
    listener->Wait();
    EXPECT_TRUE(listener->canceled());
  }
}

}  // namespace content::protocol
