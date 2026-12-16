// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/child/font_data/font_data_manager.h"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/heap_array.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/files/memory_mapped_file.h"
#include "base/functional/bind.h"
#include "base/i18n/case_conversion.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/lock.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "content/common/features.h"
#include "content/public/child/child_thread.h"
#include "skia/ext/font_utils.h"
#if BUILDFLAG(IS_WIN)
#include "base/task/thread_pool.h"
#include "third_party/blink/public/web/win/web_font_rendering.h"
#include "third_party/skia/src/ports/SkTypeface_win_dw.h"  // nogncheck
#endif
#if !BUILDFLAG(IS_WIN)
#if BUILDFLAG(IS_ANDROID)
#include "third_party/skia/include/ports/SkFontMgr_android.h"
#endif
#include "third_party/skia/include/ports/SkTypeface_fontations.h"
#endif

namespace font_data_service {

namespace {

constexpr size_t kTypefaceCacheSize = 128;
constexpr size_t kUnmatchedFamilyCacheSize = 64;

std::optional<std::string> CanonicalizeFontFamilyNameForCache(
    std::optional<std::string> name) {
  if (name) {
    return base::UTF16ToUTF8(base::i18n::FoldCase(base::UTF8ToUTF16(*name)));
  }
  return std::nullopt;
}

// Binds a pending receiver. Must be invoked from the main thread.
void BindHostReceiverOnMainThread(
    mojo::PendingReceiver<font_data_service::mojom::FontDataService>
        pending_receiver) {
  content::ChildThread::Get()->BindHostReceiver(std::move(pending_receiver));
}

mojom::TypefaceSlant ConvertToMojomFontStyle(SkFontStyle::Slant slant) {
  switch (slant) {
    case SkFontStyle::Slant::kUpright_Slant:
      return mojom::TypefaceSlant::kRoman;
    case SkFontStyle::Slant::kItalic_Slant:
      return mojom::TypefaceSlant::kItalic;
    case SkFontStyle::Slant::kOblique_Slant:
      return mojom::TypefaceSlant::kOblique;
  }
  NOTREACHED();
}

UNSAFE_BUFFER_USAGE std::vector<std::string> bcp47ArrayToVector(
    const char* bcp47_array[],
    int bcp47_count) {
  std::vector<std::string> bcp47s;
  bcp47s.reserve(bcp47_count);

  // SAFETY: Skia passes BCP47 language tags as an array of `bcp47_count`
  // null-terminated c-style strings. Generate an equivalent
  // std::vector<std::string> to pass over mojo.
  for (int i = 0; i < bcp47_count; ++i) {
    bcp47s.emplace_back(UNSAFE_BUFFERS(bcp47_array[i]));
  }

  return bcp47s;
}
}  // namespace

FontDataManager::FontDataManager()
    : typeface_cache_(kTypefaceCacheSize),
      resolved_typeface_cache_(kTypefaceCacheSize),
      unmatched_families_(kUnmatchedFamilyCacheSize),
      main_task_runner_(base::SingleThreadTaskRunner::GetCurrentDefault()) {
}

FontDataManager::~FontDataManager() {
  CHECK(main_task_runner_->RunsTasksInCurrentSequence());
  font_data_service_slot_.reset();
}

// static
void FontDataManager::CreateAndInitialize() {
  sk_sp<FontDataManager> font_data_manager = sk_make_sp<FontDataManager>();

#if BUILDFLAG(IS_WIN)
  if (base::FeatureList::IsEnabled(features::kFontDataManagerPrewarming)) {
    blink::WebFontRendering::SetFontPrewarmer(font_data_manager.get());
  }
#endif
  skia::OverrideDefaultSkFontMgr(font_data_manager);
}

#if BUILDFLAG(IS_WIN)
bool FontDataManager::IsFontServiceConnected() const {
  return is_font_service_connected_.load(std::memory_order_relaxed);
}

void FontDataManager::PrewarmFamily(const blink::WebString& family_name) {
  PrewarmFamilyImpl(family_name, base::OnceClosure());
}

void FontDataManager::PrewarmFamilyForTesting(  // IN-TEST
    const blink::WebString& family_name,
    base::OnceClosure completion_callback) {
  PrewarmFamilyImpl(family_name, std::move(completion_callback));
}

void FontDataManager::PrewarmFamilyImpl(const blink::WebString& family_name,
                                        base::OnceClosure completion_callback) {
  CHECK(main_task_runner_->RunsTasksInCurrentSequence());
  CHECK(base::FeatureList::IsEnabled(features::kFontDataManagerPrewarming));
  if (family_name.IsEmpty()) {
    if (completion_callback) {
      std::move(completion_callback).Run();
    }
    return;
  }

  if (!prewarm_task_runner_) {
    CHECK(content::ChildThread::Get());
    InitializePrewarmer();
  }

  prewarm_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](sk_sp<FontDataManager> font_data_manager, std::string family_name,
             base::OnceClosure completion_callback) {
            font_data_manager->PrewarmFamilyOnWorker(
                std::move(family_name), std::move(completion_callback));
          },
          sk_ref_sp(this), family_name.Utf8(), std::move(completion_callback)));
}
#endif  // BUILDFLAG(IS_WIN)

int FontDataManager::onCountFamilies() const {
  base::AutoLock locked(family_names_lock_);
  if (family_names_.empty()) {
    GetAllFamilyNamesLockRequired();
  }

  return family_names_.size();
}

void FontDataManager::onGetFamilyName(int index,
                                      SkString* requested_family_name) const {
  if (index < 0) {
    return;
  }

  base::AutoLock locked(family_names_lock_);
  if (family_names_.empty()) {
    GetAllFamilyNamesLockRequired();
  }

  size_t family_index = static_cast<size_t>(index);
  if (family_index >= family_names_.size()) {
    return;
  }

  *requested_family_name = SkString(family_names_[family_index]);
}

sk_sp<SkFontStyleSet> FontDataManager::onCreateStyleSet(int index) const {
  NOTREACHED();
}

sk_sp<SkFontStyleSet> FontDataManager::onMatchFamily(
    const char requested_family_name[]) const {
  NOTREACHED();
}

sk_sp<SkTypeface> FontDataManager::onMatchFamilyStyle(
    const char requested_family_name[],
    const SkFontStyle& requested_style) const {
  // NOTE: requested_family_name can be null to get default font.
  std::string cpp_requested_family_name;
  if (requested_family_name) {
    cpp_requested_family_name = requested_family_name;
  }

  MatchFamilyRequest request(cpp_requested_family_name,
                             requested_style.weight(), requested_style.width(),
                             requested_style.slant());
  std::optional<sk_sp<SkTypeface>> typeface_result = TryGetFromCache(request);
  if (typeface_result) {
    return *typeface_result;
  }
  if (IsKnownUnmatchedFamily(request)) {
    return nullptr;
  }

  // Proxy the font request to the font service.
  mojom::TypefaceStylePtr style(mojom::TypefaceStyle::New());
  style->weight = requested_style.weight();
  style->width = requested_style.width();
  style->slant = ConvertToMojomFontStyle(requested_style.slant());

  mojom::MatchFamilyNameResponsePtr response;
  {
    TRACE_EVENT1("fonts", "FontDataManager::onMatchFamilyStyle", "family_name",
                 cpp_requested_family_name);
    if (!GetRemoteFontDataService().MatchFamilyName(
            cpp_requested_family_name, std::move(style), &response)) {
      SetFontServiceDisconnected();
    }
  }

  // Update the cache with the resulting typeface even in case of a failure to
  // avoid calling the font service again. Failed typeface will go to the font
  // fallback stack.
  sk_sp<SkTypeface> typeface =
      CreateTypefaceFromMatchResponse(request, std::move(response));
  AddToCache(request, typeface);
  return typeface;
}

sk_sp<SkTypeface> FontDataManager::onMatchFamilyStyleCharacter(
    const char requested_family_name[],
    const SkFontStyle& requested_style,
    const char* bcp47[],
    int bcp47_count,
    SkUnichar character) const {
  // NOTE: requested_family_name can be null to get default font.
  std::string cpp_requested_family_name;
  if (requested_family_name) {
    cpp_requested_family_name = requested_family_name;
  }

  // Proxy the font request to the font service.
  mojom::TypefaceStylePtr style(mojom::TypefaceStyle::New());
  style->weight = requested_style.weight();
  style->width = requested_style.width();
  style->slant = ConvertToMojomFontStyle(requested_style.slant());

  mojom::MatchFamilyNameResultPtr match_result;
  {
    TRACE_EVENT1("fonts", "FontDataManager::onMatchFamilyStyleCharacter",
                 "family_name", cpp_requested_family_name);

    // SAFETY: Skia passes BCP47 language tags as an array of `bcp47_count`
    // null-terminated c-style strings. Generate an equivalent
    // std::vector<std::string> to pass over mojo.
    bool ipc_succeeded = GetRemoteFontDataService().MatchFamilyNameCharacter(
        cpp_requested_family_name, std::move(style),
        UNSAFE_BUFFERS(bcp47ArrayToVector(bcp47, bcp47_count)), character,
        &match_result);
    if (!ipc_succeeded) {
      SetFontServiceDisconnected();
    }
  }

  return CreateTypefaceFromMatchResult(std::move(match_result));
}

sk_sp<SkTypeface> FontDataManager::onMakeFromData(sk_sp<SkData> data,
                                                  int ttc_index) const {
  return makeFromStream(std::make_unique<SkMemoryStream>(std::move(data)),
                        ttc_index);
}

sk_sp<SkTypeface> FontDataManager::onMakeFromStreamIndex(
    std::unique_ptr<SkStreamAsset> stream,
    int ttc_index) const {
  SkFontArguments args;
  args.setCollectionIndex(ttc_index);
  return onMakeFromStreamArgs(std::move(stream), args);
}

sk_sp<SkTypeface> FontDataManager::onMakeFromStreamArgs(
    std::unique_ptr<SkStreamAsset> stream,
    const SkFontArguments& args) const {
  TRACE_EVENT1("fonts", "FontDataManager::onMakeFromStreamArgs", "size",
               stream->getLength());
#if BUILDFLAG(IS_WIN)
  return DWriteFontTypeface::MakeFromStream(std::move(stream), args);
#else
  return SkTypeface_Make_Fontations(std::move(stream), args);
#endif
}

sk_sp<SkTypeface> FontDataManager::onMakeFromFile(const char path[],
                                                  int ttc_index) const {
  std::unique_ptr<SkStreamAsset> stream = SkStream::MakeFromFile(path);
  return stream ? makeFromStream(std::move(stream), ttc_index) : nullptr;
}

sk_sp<SkTypeface> FontDataManager::onLegacyMakeTypeface(
    const char requested_family_name[],
    SkFontStyle requested_style) const {
  std::optional<std::string> cpp_requested_family_name;
  if (requested_family_name) {
    cpp_requested_family_name = requested_family_name;
  }

  MatchFamilyRequest request(cpp_requested_family_name,
                             requested_style.weight(), requested_style.width(),
                             requested_style.slant());
  std::optional<sk_sp<SkTypeface>> typeface_result = TryGetFromCache(request);
  if (typeface_result) {
    return *typeface_result;
  }

  // Proxy the font request to the font service.
  mojom::TypefaceStylePtr style(mojom::TypefaceStyle::New());
  style->weight = requested_style.weight();
  style->width = requested_style.width();
  style->slant = ConvertToMojomFontStyle(requested_style.slant());

  mojom::MatchFamilyNameResultPtr match_result;
  {
    TRACE_EVENT1("fonts", "FontDataManager::onLegacyMakeTypeface",
                 "family_name", cpp_requested_family_name);

    if (!GetRemoteFontDataService().LegacyMakeTypeface(
            cpp_requested_family_name, std::move(style), &match_result)) {
      SetFontServiceDisconnected();
    }
  }

  auto typeface = CreateTypefaceFromMatchResult(std::move(match_result));
  // Update the cache with the resulting typeface even in case of a failure to
  // avoid calling the font service again. Failed typeface will go to the font
  // fallback stack.
  AddToCache(request, typeface);

  return typeface;
}

void FontDataManager::SetFontServiceForTesting(
    mojo::PendingRemote<font_data_service::mojom::FontDataService>
        font_data_service) {
  mojo::Remote<font_data_service::mojom::FontDataService>& remote =
      font_data_service_slot_.GetOrCreateValue();
  remote.Bind(std::move(font_data_service));
#if BUILDFLAG(IS_WIN)
  // Safe because `font_data_service_slot_` is reset in
  // `ShutdownPrewarmerForTesting()` and `~FontDataManager()`.
  remote.set_disconnect_handler(base::BindOnce(
      &FontDataManager::SetFontServiceDisconnected, base::Unretained(this)));
#endif
}

#if BUILDFLAG(IS_WIN)
void FontDataManager::InitializePrewarmerForTesting(  // IN-TEST
    mojo::PendingRemote<font_data_service::mojom::FontDataService>
        font_data_service) {
  CHECK(!prewarm_task_runner_);
  prewarm_task_runner_ = base::ThreadPool::CreateSequencedTaskRunner(
      {base::TaskPriority::USER_VISIBLE, base::MayBlock()});
  prewarm_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](sk_sp<FontDataManager> font_data_manager,
             mojo::PendingRemote<font_data_service::mojom::FontDataService>
                 font_data_service) {
            font_data_manager->SetFontServiceForTesting(  // IN-TEST
                std::move(font_data_service));
          },
          sk_ref_sp(this), std::move(font_data_service)));
}

void FontDataManager::ShutdownPrewarmerForTesting(  // IN-TEST
    base::OnceClosure completion_callback) {
  CHECK(main_task_runner_->RunsTasksInCurrentSequence());
  CHECK(prewarm_task_runner_);

  prewarm_task_runner_->PostTaskAndReply(
      FROM_HERE,
      base::BindOnce(
          [](sk_sp<FontDataManager> font_data_manager) {
            font_data_manager->font_data_service_slot_.reset();
          },
          sk_ref_sp(this)),
      base::BindOnce(
          [](sk_sp<FontDataManager> font_data_manager,
             base::OnceClosure completion_callback) {
            font_data_manager->prewarm_task_runner_.reset();
            std::move(completion_callback).Run();
          },
          sk_ref_sp(this), std::move(completion_callback)));
}
#endif  // BUILDFLAG(IS_WIN)

size_t FontDataManager::GetMappedFilesCountForTesting() const {
  base::AutoLock locked(mapped_files_lock_);
  return mapped_files_.size();
}

#if BUILDFLAG(IS_WIN)
void FontDataManager::InitializePrewarmer() {
  CHECK(main_task_runner_->RunsTasksInCurrentSequence());
  CHECK(!prewarm_task_runner_);
  CHECK(base::FeatureList::IsEnabled(features::kFontDataManagerPrewarming));

  prewarm_task_runner_ = base::ThreadPool::CreateSequencedTaskRunner(
      {base::TaskPriority::USER_VISIBLE, base::MayBlock()});
}

void FontDataManager::PrewarmFamilyOnWorker(
    std::string family_name,
    base::OnceClosure completion_callback) {
  CHECK(base::FeatureList::IsEnabled(features::kFontDataManagerPrewarming));
  SkFontStyle requested_style;
  MatchFamilyRequest request(family_name, requested_style.weight(),
                             requested_style.width(), requested_style.slant());
  if (TryGetFromCache(request) || IsKnownUnmatchedFamily(request)) {
    if (completion_callback) {
      std::move(completion_callback).Run();
    }
    return;
  }

  auto style = mojom::TypefaceStyle::New();
  style->weight = requested_style.weight();
  style->width = requested_style.width();
  style->slant = ConvertToMojomFontStyle(requested_style.slant());
  GetRemoteFontDataService().MatchFamilyName(
      family_name, std::move(style),
      base::BindOnce(
          [](sk_sp<FontDataManager> font_data_manager,
             MatchFamilyRequest request, base::OnceClosure completion_callback,
             mojom::MatchFamilyNameResponsePtr response) {
            sk_sp<SkTypeface> typeface =
                font_data_manager->CreateTypefaceFromMatchResponse(
                    request, std::move(response));
            if (typeface) {
              font_data_manager->AddToCache(request, std::move(typeface));
            }
            if (completion_callback) {
              std::move(completion_callback).Run();
            }
          },
          sk_ref_sp(this), std::move(request), std::move(completion_callback)));
}
#endif  // BUILDFLAG(IS_WIN)

font_data_service::mojom::FontDataService&
FontDataManager::GetRemoteFontDataService() const {
  mojo::Remote<font_data_service::mojom::FontDataService>& remote =
      font_data_service_slot_.GetOrCreateValue();

  if (!remote) {
    if (main_task_runner_->RunsTasksInCurrentSequence()) {
      BindHostReceiverOnMainThread(remote.BindNewPipeAndPassReceiver());
    } else {
      main_task_runner_->PostTask(
          FROM_HERE, base::BindOnce(&BindHostReceiverOnMainThread,
                                    remote.BindNewPipeAndPassReceiver()));
    }
#if BUILDFLAG(IS_WIN)
    // Safe because `FontDataManager` is leaked for the lifetime of the child
    // process via `skia::OverrideDefaultSkFontMgr()` in production, and
    // `font_data_service_slot_` is reset before destruction in tests.
    remote.set_disconnect_handler(base::BindOnce(
        &FontDataManager::SetFontServiceDisconnected, base::Unretained(this)));
#endif
  }
  return *remote;
}

void FontDataManager::SetFontServiceDisconnected() const {
#if BUILDFLAG(IS_WIN)
  // When a [Sync] Mojo call fails due to peer closure, MultiplexRouter defers
  // InterfaceEndpointClient::NotifyError() (which updates
  // Remote::is_connected() and runs the disconnect handler) to a posted task.
  // Track disconnection explicitly so IsFontServiceConnected() returns false
  // immediately on the same stack frame in
  // FontCache::GetLastResortFallbackFont().
  is_font_service_connected_.store(false, std::memory_order_relaxed);
#endif
}

sk_sp<SkTypeface> FontDataManager::CreateTypefaceFromMatchResult(
    mojom::MatchFamilyNameResultPtr match_result) const {
  // Create the resulting typeface from the data received from the font
  // service.
  sk_sp<SkTypeface> typeface;
  if (match_result && match_result->typeface_data) {
    const uint32_t typeface_id =
        base::FeatureList::IsEnabled(
            features::kFontDataManagerCacheResolvedTypefaces)
            ? match_result->typeface_id
            : 0;
    if (typeface_id != 0) {
      base::AutoLock locked(typeface_cache_lock_);
      auto iter = resolved_typeface_cache_.Get(typeface_id);
      if (iter != resolved_typeface_cache_.end()) {
        return iter->second;
      }
    }

    // Attempt to create the SkFontArguments args.
    base::HeapArray<SkFontArguments::VariationPosition::Coordinate>
        typeface_axis;
    SkFontArguments args;
    args.setSyntheticBold(match_result->synthetic_bold);
    args.setSyntheticOblique(match_result->synthetic_oblique);
    args.setCollectionIndex(match_result->ttc_index);
    if (match_result->variation_position &&
        match_result->variation_position->coordinateCount > 0) {
      typeface_axis =
          base::HeapArray<SkFontArguments::VariationPosition::Coordinate>::
              Uninit(match_result->variation_position->coordinates.size());
      for (size_t i = 0;
           i < match_result->variation_position->coordinates.size(); i++) {
        const auto& coordinate =
            match_result->variation_position->coordinates[i];
        typeface_axis[i] = {.axis = coordinate->axis,
                            .value = coordinate->value};
      }
      args.setVariationDesignPosition(
          {.coordinates = typeface_axis.data(),
           .coordinateCount = base::checked_cast<int>(typeface_axis.size())});
    }

    // Attempt to create the typeface data based on the match result.
    if (match_result->typeface_data->is_font_file()) {
      TRACE_EVENT("fonts", "FontDataManager - using mapped file");

      // If the file's unique ID is already present in `mapped_files_`, we must
      // reuse it to avoid re-creating a memory mapped file for each match
      // request that resolves to the same font file.
      base::MemoryMappedFile* file_mapping = nullptr;
      {
        base::AutoLock locked(mapped_files_lock_);

        std::unique_ptr<base::MemoryMappedFile>& mapped_files_entry =
            mapped_files_[match_result->typeface_data->get_font_file()->id];
        if (!mapped_files_entry) {
          auto new_mapping = std::make_unique<base::MemoryMappedFile>();
          if (new_mapping->Initialize(std::move(
                  match_result->typeface_data->get_font_file()->file_handle))) {
            mapped_files_entry = std::move(new_mapping);
            base::UmaHistogramCounts1000(
                "Chrome.FontDataManager.NumMappedFiles", mapped_files_.size());
          }
        }
        file_mapping = mapped_files_entry.get();
      }

      if (file_mapping) {
        const base::span<const uint8_t> font_data = file_mapping->bytes();
        typeface = onMakeFromStreamArgs(
            SkMemoryStream::MakeDirect(font_data.data(), font_data.size()),
            args);
      }
    } else if (match_result->typeface_data->is_region() &&
               match_result->typeface_data->get_region().IsValid()) {
      TRACE_EVENT("fonts", "FontDataManager - using shared memory");
      base::ReadOnlySharedMemoryRegion font_data_memory_region =
          std::move(match_result->typeface_data->get_region());
      const void* mapped_memory = nullptr;
      size_t mapped_size = 0;
      // Map the memory (if needed) and keep it alive for the lifetime of this
      // process. A cache is used to avoid mapping the same memory space
      // multiple time.
      {
        base::AutoLock locked(mapped_regions_lock_);

        const auto iter =
            mapped_regions_.find(font_data_memory_region.GetGUID());

        if (iter != mapped_regions_.end()) {
          mapped_memory = iter->second.data();
          mapped_size = iter->second.size();
        } else {
          base::ReadOnlySharedMemoryMapping mapping =
              font_data_memory_region.Map();
          if (mapping.IsValid()) {
            mapped_memory = mapping.data();
            mapped_size = mapping.size();
            mapped_regions_.emplace(font_data_memory_region.GetGUID(),
                                    std::move(mapping));
          }
        }
      }

      // Create the memory stream from the mapped memory.
      if (mapped_memory && mapped_size > 0) {
        typeface = onMakeFromStreamArgs(
            SkMemoryStream::MakeDirect(mapped_memory, mapped_size), args);
      }
    }

#if BUILDFLAG(IS_ANDROID)
    // Apply `SkFontMgr_Android`'s `fonts.xml` family name so `getFamilyName()`
    // matches what `FontDataServiceImpl::CreateMatchFamilyNameResult()` sent
    // (a raw `SkTypeface_Fontations` reports the TTF `name` table instead).
    typeface = SkTypeface_Make_AndroidSystem(std::move(typeface),
                                             match_result->family_name);
#endif

    if (typeface_id != 0 && typeface) {
      base::AutoLock locked(typeface_cache_lock_);
      auto iter = resolved_typeface_cache_.Get(typeface_id);
      if (iter != resolved_typeface_cache_.end()) {
        return iter->second;
      }
      resolved_typeface_cache_.Put(typeface_id, typeface);
    }
  }

  return typeface;
}

void FontDataManager::GetAllFamilyNamesLockRequired() const {
  if (!GetRemoteFontDataService().GetAllFamilyNames(&family_names_)) {
    SetFontServiceDisconnected();
  }
}

std::optional<sk_sp<SkTypeface>> FontDataManager::TryGetFromCache(
    const FontDataManager::MatchFamilyRequest& request) const {
  base::AutoLock locked(typeface_cache_lock_);
  auto iter = typeface_cache_.Get(request);
  if (iter != typeface_cache_.end()) {
    return iter->second;
  }

  return std::nullopt;
}

void FontDataManager::AddToCache(
    const FontDataManager::MatchFamilyRequest& request,
    sk_sp<SkTypeface> typeface) const {
  base::AutoLock locked(typeface_cache_lock_);
  typeface_cache_.Put(std::move(request), typeface);
}

sk_sp<SkTypeface> FontDataManager::CreateTypefaceFromMatchResponse(
    const MatchFamilyRequest& request,
    mojom::MatchFamilyNameResponsePtr response) const {
  if (!response) {
    return nullptr;
  }
  if (response->is_result()) {
    return CreateTypefaceFromMatchResult(std::move(response->get_result()));
  }
  if (response->is_failure() &&
      response->get_failure() == mojom::MatchFamilyNameFailure::kNoSuchFamily) {
    AddUnmatchedFamily(request);
  }
  return nullptr;
}

bool FontDataManager::IsKnownUnmatchedFamily(
    const MatchFamilyRequest& request) const {
  if (!request.name || request.name->empty()) {
    return false;
  }
  base::AutoLock locked(unmatched_families_lock_);
  return unmatched_families_.Get(*request.name) != unmatched_families_.end();
}

void FontDataManager::AddUnmatchedFamily(
    const MatchFamilyRequest& request) const {
  if (!request.name || request.name->empty()) {
    return;
  }
  base::AutoLock locked(unmatched_families_lock_);
  unmatched_families_.Put(std::string(*request.name));
}

FontDataManager::MatchFamilyRequest::MatchFamilyRequest(
    std::optional<std::string> name,
    int weight,
    int width,
    SkFontStyle::Slant slant)
    : name(CanonicalizeFontFamilyNameForCache(std::move(name))),
      weight(weight),
      width(width),
      slant(slant) {}
FontDataManager::MatchFamilyRequest::MatchFamilyRequest(
    const MatchFamilyRequest&) = default;
FontDataManager::MatchFamilyRequest::MatchFamilyRequest(
    FontDataManager::MatchFamilyRequest&&) = default;
FontDataManager::MatchFamilyRequest::~MatchFamilyRequest() = default;

}  // namespace font_data_service
