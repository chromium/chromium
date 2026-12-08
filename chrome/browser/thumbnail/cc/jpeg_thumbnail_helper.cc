// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/thumbnail/cc/jpeg_thumbnail_helper.h"

#include <algorithm>
#include <string>

#include "base/check_op.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "skia/ext/image_operations.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "ui/gfx/codec/jpeg_codec.h"

namespace thumbnail {
namespace {

constexpr char kJpegExtension[] = ".jpeg";

SkBitmap ResizeBitmap(const SkBitmap& bitmap) {
  constexpr int kScale = 2;
  int width = bitmap.width() / kScale;
  int height = bitmap.height() / kScale;

  SkIRect dest_subset = {0, 0, width, height};

  SkBitmap output = skia::ImageOperations::Resize(
      bitmap, skia::ImageOperations::RESIZE_BETTER, width, height, dest_subset);
  output.setImmutable();
  return output;
}

void CompressTask(
    const SkBitmap& bitmap,
    base::OnceCallback<void(std::vector<uint8_t>)> post_processing_task) {
  constexpr int kCompressionQuality = 97;
  std::optional<std::vector<uint8_t>> data =
      gfx::JPEGCodec::Encode(ResizeBitmap(bitmap), kCompressionQuality);

  std::move(post_processing_task)
      .Run(data.has_value() ? std::move(*data) : std::vector<uint8_t>());
}

void WriteTask(base::FilePath file_path,
               std::vector<uint8_t> compressed_data,
               base::OnceCallback<void(bool)> post_write_task) {
  CHECK(!compressed_data.empty(), base::NotFatalUntil::M163);

  if (!base::WriteFile(file_path, compressed_data)) {
    base::DeleteFile(file_path);
    std::move(post_write_task).Run(false);
    return;
  }

  std::move(post_write_task).Run(true);
}

void ReadTask(base::FilePath file_path,
              base::OnceCallback<void(std::optional<std::vector<uint8_t>>)>
                  post_read_task) {
  std::optional<std::vector<uint8_t>> read_data =
      base::ReadFileToBytes(file_path);

  if (!read_data.has_value()) {
    base::DeleteFile(file_path);
  }

  std::move(post_read_task).Run(std::move(read_data));
}

void DeleteTask(base::FilePath file_path) {
  if (base::PathExists(file_path)) {
    base::DeleteFile(file_path);
  }
}

void RenameTask(base::FilePath from_path,
                base::FilePath to_path,
                base::OnceCallback<void(bool)> post_rename_task) {
  bool success = base::ReplaceFile(from_path, to_path, /*error=*/nullptr);
  if (!success) {
    base::DeleteFile(to_path);
  }
  std::move(post_rename_task).Run(success);
}

void DeleteAllExceptForIdsTask(base::FilePath base_path_,
                               absl::flat_hash_set<base::FilePath> safe_files) {
  if (!base::PathExists(base_path_)) {
    return;
  }

  base::FileEnumerator file_iter(base_path_, false,
                                 base::FileEnumerator::FILES);
  while (!file_iter.Next().empty()) {
    base::FilePath name = file_iter.GetInfo().GetName();
    if (name.MatchesExtension(kJpegExtension) && !safe_files.contains(name)) {
      base::FilePath child = base_path_.Append(name);
      base::DeleteFile(child);
    }
  }
}

}  // anonymous namespace

JpegThumbnailHelper::JpegThumbnailHelper(
    const base::FilePath& base_path,
    scoped_refptr<base::SequencedTaskRunner> file_task_runner)
    : base_path_(base_path),
      default_task_runner_(base::SequencedTaskRunner::GetCurrentDefault()),
      file_task_runner_(file_task_runner) {}

JpegThumbnailHelper::~JpegThumbnailHelper() {
  CHECK(default_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M163);
}

void JpegThumbnailHelper::Compress(
    const SkBitmap& bitmap,
    base::OnceCallback<void(std::vector<uint8_t>)> post_processing_task) {
  CHECK(default_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M163);
  base::ThreadPool::PostTask(
      FROM_HERE,
      {base::TaskPriority::USER_VISIBLE,
       base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
      base::BindOnce(&CompressTask, bitmap,
                     base::BindPostTask(default_task_runner_,
                                        std::move(post_processing_task))));
}

void JpegThumbnailHelper::Write(
    TabId tab_id,
    std::vector<uint8_t> compressed_data,
    base::OnceCallback<void(bool)> post_write_task) {
  CHECK(default_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M163);
  base::FilePath file_path = GetJpegFilePath(tab_id);
  file_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&WriteTask, file_path, std::move(compressed_data),
                     base::BindPostTask(default_task_runner_,
                                        std::move(post_write_task))));
}

void JpegThumbnailHelper::Read(
    TabId tab_id,
    base::OnceCallback<void(std::optional<std::vector<uint8_t>>)>
        post_read_task) {
  CHECK(default_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M163);
  base::FilePath file_path = GetJpegFilePath(tab_id);
  file_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&ReadTask, file_path,
                                base::BindPostTask(default_task_runner_,
                                                   std::move(post_read_task))));
}

void JpegThumbnailHelper::Delete(TabId tab_id) {
  CHECK(default_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M163);
  base::FilePath file_path = GetJpegFilePath(tab_id);
  file_task_runner_->PostTask(FROM_HERE,
                              base::BindOnce(&DeleteTask, file_path));
}

void JpegThumbnailHelper::Rename(
    TabId old_tab_id,
    TabId new_tab_id,
    base::OnceCallback<void(bool)> post_rename_task) {
  CHECK(default_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M163);
  CHECK_NE(old_tab_id, new_tab_id);
  file_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&RenameTask, GetJpegFilePath(old_tab_id),
                     GetJpegFilePath(new_tab_id),
                     base::BindPostTask(default_task_runner_,
                                        std::move(post_rename_task))));
}

void JpegThumbnailHelper::DeleteAllExceptForIds(std::vector<TabId> tab_ids) {
  CHECK(default_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M163);
  absl::flat_hash_set<base::FilePath> file_names(tab_ids.size());
  for (TabId tab_id : tab_ids) {
    file_names.insert(GetJpegFileName(tab_id));
  }
  file_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&DeleteAllExceptForIdsTask, base_path_,
                                std::move(file_names)));
}

base::FilePath JpegThumbnailHelper::GetJpegFilePath(TabId tab_id) {
  return base_path_.Append(GetJpegFileName(tab_id));
}

base::FilePath JpegThumbnailHelper::GetJpegFileName(TabId tab_id) {
  return base::FilePath(base::NumberToString(tab_id))
      .AddExtension(kJpegExtension);
}

}  // namespace thumbnail
