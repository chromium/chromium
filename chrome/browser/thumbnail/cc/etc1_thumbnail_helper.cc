// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/thumbnail/cc/etc1_thumbnail_helper.h"

#include "base/check_op.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_util.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/android/resources/etc1_utils.h"

namespace thumbnail {
namespace {

void CompressTask(SkBitmap raw_data,
                  bool supports_etc_non_power_of_two,
                  base::OnceCallback<void(sk_sp<SkPixelRef>, const gfx::Size&)>
                      post_compression_task) {
  sk_sp<SkPixelRef> compressed_data =
      ui::Etc1::CompressBitmap(raw_data, supports_etc_non_power_of_two);
  gfx::Size content_size = compressed_data
                               ? gfx::Size(raw_data.width(), raw_data.height())
                               : gfx::Size();
  std::move(post_compression_task)
      .Run(std::move(compressed_data), content_size);
}

void WriteTask(base::FilePath file_path,
               sk_sp<SkPixelRef> compressed_data,
               float scale,
               const gfx::Size& content_size,
               base::OnceClosure post_write_task) {
  CHECK(compressed_data, base::NotFatalUntil::M163);

  base::File file(file_path,
                  base::File::FLAG_CREATE_ALWAYS | base::File::FLAG_WRITE);

  bool success =
      ui::Etc1::WriteToFile(&file, content_size, scale, compressed_data);

  file.Close();

  if (!success) {
    base::DeleteFile(file_path);
  }

  std::move(post_write_task).Run();
}

void ReadTask(
    base::FilePath file_path,
    base::OnceCallback<void(sk_sp<SkPixelRef>, float, const gfx::Size&)>
        post_read_task) {
  gfx::Size content_size;
  float scale = 0.f;
  sk_sp<SkPixelRef> compressed_data;

  base::File file(file_path, base::File::FLAG_OPEN | base::File::FLAG_READ);
  if (file.IsValid()) {
    bool valid_contents =
        ui::Etc1::ReadFromFile(&file, &content_size, &scale, &compressed_data);
    file.Close();

    if (!valid_contents) {
      content_size.SetSize(0, 0);
      scale = 0.f;
      compressed_data.reset();
      base::DeleteFile(file_path);
    }
  }

  std::move(post_read_task)
      .Run(std::move(compressed_data), scale, content_size);
}

void DeleteTask(base::FilePath file_path) {
  if (base::PathExists(file_path)) {
    base::DeleteFile(file_path);
  }
}

void RenameTask(base::FilePath from_path, base::FilePath to_path) {
  if (!base::ReplaceFile(from_path, to_path, /*error=*/nullptr)) {
    base::DeleteFile(to_path);
  }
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
    if (name.Extension().empty() && !safe_files.contains(name)) {
      base::FilePath child = base_path_.Append(name);
      base::DeleteFile(child);
    }
  }
}

void DecompressTask(
    base::OnceCallback<void(bool, const SkBitmap&)> post_decompression_callback,
    sk_sp<SkPixelRef> compressed_data,
    const gfx::Size& content_size) {
  SkBitmap raw_data_small =
      ui::Etc1::DecompressBitmap(content_size, compressed_data);
  const bool success = !raw_data_small.empty();
  std::move(post_decompression_callback)
      .Run(success, std::move(raw_data_small));
}

void PostDecompressTask(
    base::OnceCallback<void(bool, const SkBitmap&)> post_decompression_callback,
    sk_sp<SkPixelRef> compressed_data,
    float /*scale*/,
    const gfx::Size& content_size) {
  base::ThreadPool::PostTask(
      FROM_HERE,
      {base::TaskPriority::USER_VISIBLE,
       base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
      base::BindOnce(&DecompressTask, std::move(post_decompression_callback),
                     std::move(compressed_data), content_size));
}

}  // anonymous namespace

Etc1ThumbnailHelper::Etc1ThumbnailHelper(
    const base::FilePath& base_path,
    scoped_refptr<base::SequencedTaskRunner> file_task_runner)
    : base_path_(base_path),
      default_task_runner_(base::SequencedTaskRunner::GetCurrentDefault()),
      file_task_runner_(file_task_runner) {}

Etc1ThumbnailHelper::~Etc1ThumbnailHelper() {
  CHECK(default_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M163);
}

void Etc1ThumbnailHelper::Compress(
    SkBitmap raw_data,
    bool supports_etc_non_power_of_two,
    base::OnceCallback<void(sk_sp<SkPixelRef>, const gfx::Size&)>
        post_compression_task) {
  CHECK(default_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M163);
  base::ThreadPool::PostTask(
      FROM_HERE,
      {base::TaskPriority::BEST_EFFORT,
       base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
      base::BindOnce(&CompressTask, raw_data, supports_etc_non_power_of_two,
                     base::BindPostTask(default_task_runner_,
                                        std::move(post_compression_task))));
}

void Etc1ThumbnailHelper::Write(TabId tab_id,
                                sk_sp<SkPixelRef> compressed_data,
                                float scale,
                                const gfx::Size& content_size,
                                base::OnceClosure post_write_task) {
  CHECK(default_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M163);
  base::FilePath file_path = GetFilePath(tab_id);
  file_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&WriteTask, file_path, compressed_data, scale,
                     content_size,
                     base::BindPostTask(default_task_runner_,
                                        std::move(post_write_task))));
}

// Note: When calling this function, please check that the correct thread is
// being bound to for post_read_task
void Etc1ThumbnailHelper::Read(
    TabId tab_id,
    base::OnceCallback<void(sk_sp<SkPixelRef>, float, const gfx::Size&)>
        post_read_task) {
  CHECK(default_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M163);
  base::FilePath file_path = GetFilePath(tab_id);
  file_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&ReadTask, file_path, std::move(post_read_task)));
}

void Etc1ThumbnailHelper::Delete(TabId tab_id) {
  CHECK(default_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M163);
  base::FilePath file_path = GetFilePath(tab_id);
  file_task_runner_->PostTask(FROM_HERE,
                              base::BindOnce(&DeleteTask, file_path));
}

void Etc1ThumbnailHelper::Rename(TabId old_tab_id, TabId new_tab_id) {
  CHECK(default_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M163);
  CHECK_NE(old_tab_id, new_tab_id);
  file_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&RenameTask, GetFilePath(old_tab_id),
                                GetFilePath(new_tab_id)));
}

void Etc1ThumbnailHelper::DeleteAllExceptForIds(std::vector<int> tab_ids) {
  CHECK(default_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M163);
  absl::flat_hash_set<base::FilePath> file_names(tab_ids.size());
  for (int tab_id : tab_ids) {
    file_names.insert(GetFileName(tab_id));
  }
  file_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&DeleteAllExceptForIdsTask, base_path_,
                                std::move(file_names)));
}

void Etc1ThumbnailHelper::ReadAndDecompress(
    TabId tab_id,
    base::OnceCallback<void(bool, const SkBitmap&)> post_decompress_callback) {
  CHECK(default_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M163);
  Read(tab_id,
       base::BindOnce(&PostDecompressTask,
                      base::BindPostTask(default_task_runner_,
                                         std::move(post_decompress_callback))));
}

base::FilePath Etc1ThumbnailHelper::GetFilePath(TabId tab_id) {
  return base_path_.Append(GetFileName(tab_id));
}

base::FilePath Etc1ThumbnailHelper::GetFileName(TabId tab_id) {
  return base::FilePath(base::NumberToString(tab_id));
}

}  // namespace thumbnail
