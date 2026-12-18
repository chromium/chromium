// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/zucchini/disassembler_elf.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <array>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/compiler_specific.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_span.h"
#include "base/numerics/checked_math.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/stringprintf.h"
#include "components/zucchini/abs32_utils.h"
#include "components/zucchini/address_translator.h"
#include "components/zucchini/algorithm.h"
#include "components/zucchini/arm_utils.h"
#include "components/zucchini/buffer_source.h"
#include "components/zucchini/buffer_view.h"
#include "components/zucchini/disassembler.h"
#include "components/zucchini/image_utils.h"
#include "components/zucchini/rel32_finder.h"
#include "components/zucchini/rel32_utils.h"
#include "components/zucchini/reloc_elf.h"
#include "components/zucchini/type_elf.h"

namespace zucchini {

namespace {

constexpr uint64_t kElfImageBase = 0;
constexpr size_t kSizeBound = 0x7FFF0000;

// Threshold value for heuristics to detect THUMB2 code.
constexpr double kAArch32BitCondAlwaysDensityThreshold = 0.4;

// Bit fields for JudgeSection() return value.
enum SectionJudgement : int {
  // Bit: Section does not invalidate ELF, but may or may not be useful.
  kSectionBitSafe = 1 << 0,
  // Bit: Section useful for AddressTranslator, to map between offsets and RVAs.
  kSectionBitUsefulForAddressTranslator = 1 << 1,
  // Bit: Section useful for |offset_bound|, to estimate ELF size.
  kSectionBitUsefulForOffsetBound = 1 << 2,
  // Bit: Section potentially useful for pointer extraction.
  kSectionBitMaybeUsefulForPointers = 1 << 3,

  // The following are verdicts from combining bits, to improve semantics.
  // Default value: A section is malformed and invalidates ELF.
  kSectionIsMalformed = 0,
  // Section does not invalidate ELF, but is also not used for anything.
  kSectionIsUseless = kSectionBitSafe,
};

// Decides how a section affects ELF parsing, and returns a bit field composed
// from SectionJudgement values.
template <class TraitsT>
int JudgeSection(size_t image_size, const typename TraitsT::Elf_Shdr* section) {
  // BufferRegion uses |size_t| this can be 32-bit in some cases. For Elf64
  // |sh_addr|, |sh_offset| and |sh_size| are 64-bit this can result in
  // overflows in the subsequent validation steps.
  if (!base::IsValueInRangeForNumericType<size_t>(section->sh_addr) ||
      !base::IsValueInRangeForNumericType<size_t>(section->sh_offset) ||
      !base::IsValueInRangeForNumericType<size_t>(section->sh_size)) {
    return kSectionIsMalformed;
  }

  // Examine RVA range: Reject if numerical overflow may happen.
  if (!BufferRegion{static_cast<size_t>(section->sh_addr),
                    static_cast<size_t>(section->sh_size)}
           .FitsIn(kSizeBound)) {
    return kSectionIsMalformed;
  }

  // Examine offset range: If section takes up |image| data then be stricter.
  size_t offset_bound =
      (section->sh_type == elf::SHT_NOBITS) ? kSizeBound : image_size;
  if (!BufferRegion{static_cast<size_t>(section->sh_offset),
                    static_cast<size_t>(section->sh_size)}
           .FitsIn(offset_bound)) {
    return kSectionIsMalformed;
  }

  // Empty sections don't contribute to offset-RVA mapping. For consistency, it
  // should also not affect |offset_bounds|.
  if (section->sh_size == 0) {
    return kSectionIsUseless;
  }

  // Sections with |sh_addr == 0| are ignored because these tend to duplicates
  // (can cause problems for lookup) and uninteresting. For consistency, it
  // should also not affect |offset_bounds|.
  if (section->sh_addr == 0) {
    return kSectionIsUseless;
  }

  if (section->sh_type == elf::SHT_NOBITS) {
    // Special case for .bss sections with |sh_offset == 0| (seen in .odex),
    // which tends to cause address translation conflicts.
    if (section->sh_offset == 0) {
      return kSectionIsUseless;
    }

    // Special case for .tbss sections: These should be ignored because they may
    // have offset-RVA map that don't match other sections.
    if (section->sh_flags & elf::SHF_TLS) {
      return kSectionIsUseless;
    }

    // Section is useful for offset-RVA translation, but does not affect
    // |offset_bounds| since it can have large virtual size (e.g., .bss).
    return kSectionBitSafe | kSectionBitUsefulForAddressTranslator;
  }

  return kSectionBitSafe | kSectionBitUsefulForAddressTranslator |
         kSectionBitUsefulForOffsetBound | kSectionBitMaybeUsefulForPointers;
}

// Determines whether |section| is a reloc section.
template <class TraitsT>
bool IsRelocSection(const typename TraitsT::Elf_Shdr& section) {
  DCHECK_GT(section.sh_size, 0U);
  if (section.sh_type == elf::SHT_REL) {
    // Also validate |section.sh_entsize|, which gets used later.
    return section.sh_entsize == sizeof(typename TraitsT::Elf_Rel);
  }
  if (section.sh_type == elf::SHT_RELA) {
    return section.sh_entsize == sizeof(typename TraitsT::Elf_Rela);
  }
  return false;
}

// Determines whether |section| is a section with executable code.
template <class TraitsT>
bool IsExecSection(const typename TraitsT::Elf_Shdr& section) {
  DCHECK_GT(section.sh_size, 0U);
  return section.sh_type == elf::SHT_PROGBITS &&
         (section.sh_flags & elf::SHF_EXECINSTR) != 0;
}

}  // namespace

/******** DisassemblerElf ********/

// static.
template <class TraitsT>
bool DisassemblerElf<TraitsT>::QuickDetect(ConstBufferView image) {
  BufferSource source(image);

  // Do not consume the bytes for the magic value, as they are part of the
  // header.
  if (!source.CheckNextBytes({0x7F, 'E', 'L', 'F'})) {
    return false;
  }

  auto* header = source.GetPointer<typename Traits::Elf_Ehdr>();
  if (!header) {
    return false;
  }

  if (header->e_ident[elf::EI_CLASS] != Traits::kIdentificationClass) {
    return false;
  }

  if (header->e_ident[elf::EI_DATA] != 1) {  // Only ELFDATA2LSB is supported.
    return false;
  }

  if (header->e_type != elf::ET_EXEC && header->e_type != elf::ET_DYN) {
    return false;
  }

  if (header->e_version != 1 || header->e_ident[elf::EI_VERSION] != 1) {
    return false;
  }

  if (header->e_machine != supported_architecture()) {
    return false;
  }

  if (header->e_shentsize != sizeof(typename Traits::Elf_Shdr)) {
    return false;
  }

  return true;
}

template <class TraitsT>
DisassemblerElf<TraitsT>::~DisassemblerElf() = default;

template <class TraitsT>
ExecutableType DisassemblerElf<TraitsT>::GetExeType() const {
  return Traits::kExeType;
}

template <class TraitsT>
std::string DisassemblerElf<TraitsT>::GetExeTypeString() const {
  return Traits::kExeTypeString;
}

// |num_equivalence_iterations_| = 2 for reloc -> abs32.
template <class TraitsT>
DisassemblerElf<TraitsT>::DisassemblerElf() : Disassembler(2) {}

template <class TraitsT>
bool DisassemblerElf<TraitsT>::Parse(ConstBufferView image) {
  image_ = image;
  return ParseHeader();
}

template <class TraitsT>
std::unique_ptr<ReferenceReader> DisassemblerElf<TraitsT>::MakeReadRelocs(
    offset_t lo,
    offset_t hi) {
  DCHECK_LE(lo, hi);
  DCHECK_LE(hi, image_.size());

  ParseAndStoreInterestingSectionHeaders();
  if (reloc_section_dims_.empty()) {
    return std::make_unique<EmptyReferenceReader>();
  }

  return std::make_unique<RelocReaderElf>(
      image_, Traits::kBitness, reloc_section_dims_,
      supported_relocation_type(), lo, hi, translator_);
}

template <class TraitsT>
std::unique_ptr<ReferenceWriter> DisassemblerElf<TraitsT>::MakeWriteRelocs(
    MutableBufferView image) {
  return std::make_unique<RelocWriterElf>(image, Traits::kBitness, translator_);
}

template <class TraitsT>
bool DisassemblerElf<TraitsT>::ParseHeader() {
  BufferSource source(image_);
  // Ensure any offsets will fit within the |image_|'s bounds.
  if (!base::IsValueInRangeForNumericType<offset_t>(image_.size())) {
    return false;
  }

  // Ensures |header_| is valid later on.
  if (!QuickDetect(image_)) {
    return false;
  }

  header_ = source.GetPointer<typename Traits::Elf_Ehdr>();

  source = BufferSource(image_, header_->e_shoff);
  sections_ = source.GetArray<typename Traits::Elf_Shdr>(header_->e_shnum);
  if (sections_.empty()) {
    return false;
  }
  offset_t section_table_end =
      base::checked_cast<offset_t>(source.begin() - image_.begin());

  source = BufferSource(image_, header_->e_phoff);
  auto segments = source.GetArray<typename Traits::Elf_Phdr>(header_->e_phnum);
  if (segments.size() != header_->e_phnum) {
    return false;
  }
  offset_t segment_table_end =
      base::checked_cast<offset_t>(source.begin() - image_.begin());

  // Check string section -- even though we've stopped using them.
  elf::Elf32_Half string_section_id = header_->e_shstrndx;
  if (string_section_id >= sections_.size()) {
    return false;
  }
  size_t section_names_size = sections_[string_section_id].sh_size;
  if (section_names_size > 0) {
    // If nonempty, then last byte of string section must be null.
    source = BufferSource(image_, sections_[string_section_id].sh_offset);
    auto section_names = source.GetArray<char>(section_names_size);
    if (section_names.empty() || section_names.back() != '\0') {
      return false;
    }
  }

  // Establish bound on encountered offsets.
  offset_t offset_bound = std::max(section_table_end, segment_table_end);

  // Visits |segments| to get estimate on |offset_bound|.
  for (const typename Traits::Elf_Phdr& segment : segments) {
    // |image_.covers()| is a sufficient check except when size_t is 32 bit and
    // parsing ELF64. In such cases a value-in-range check is needed on the
    // segment. This fixes crbug/1035603.
    offset_t segment_end;
    base::CheckedNumeric<offset_t> checked_segment_end = segment.p_offset;
    checked_segment_end += segment.p_filesz;
    if (!checked_segment_end.AssignIfValid(&segment_end) ||
        !image_.covers({static_cast<size_t>(segment.p_offset),
                        static_cast<size_t>(segment.p_filesz)})) {
      return false;
    }
    offset_bound = std::max(offset_bound, segment_end);
  }

  // Visit and validate each section; add address translation data to |units|.
  std::vector<AddressTranslator::Unit> units;
  units.reserve(sections_.size());
  section_judgements_.reserve(sections_.size());

  for (const typename Traits::Elf_Shdr& section : sections_) {
    int judgement = JudgeSection<Traits>(image_.size(), &section);
    section_judgements_.push_back(judgement);
    if ((judgement & kSectionBitSafe) == 0) {
      return false;
    }

    uint32_t sh_size = base::checked_cast<uint32_t>(section.sh_size);
    offset_t sh_offset = base::checked_cast<offset_t>(section.sh_offset);
    rva_t sh_addr = base::checked_cast<rva_t>(section.sh_addr);
    if ((judgement & kSectionBitUsefulForAddressTranslator) != 0) {
      // Store mappings between RVA and offset.
      units.push_back({sh_offset, sh_size, sh_addr, sh_size});
    }
    if ((judgement & kSectionBitUsefulForOffsetBound) != 0) {
      offset_t section_end = base::checked_cast<offset_t>(sh_offset + sh_size);
      offset_bound = std::max(offset_bound, section_end);
    }
  }

  // Initialize |translator_| for offset-RVA translations. Any inconsistency
  // (e.g., 2 offsets correspond to the same RVA) would invalidate the ELF file.
  if (translator_.Initialize(std::move(units)) != AddressTranslator::kSuccess) {
    return false;
  }

  DCHECK_LE(offset_bound, image_.size());
  image_.shrink(offset_bound);
  return true;
}

template <class TraitsT>
void DisassemblerElf<TraitsT>::ParseAndStoreInterestingSectionHeaders() {
  if (has_parsed_section_headers_) {
    return;
  }
  has_parsed_section_headers_ = true;
  DCHECK(reloc_section_dims_.empty());
  DCHECK(exec_headers_.empty());
  for (size_t i = 0; i < sections_.size(); ++i) {
    const typename Traits::Elf_Shdr& section = sections_[i];
    if ((section_judgements_[i] & kSectionBitMaybeUsefulForPointers) != 0) {
      if (IsRelocSection<Traits>(section)) {
        reloc_section_dims_.emplace_back(section);
      } else if (IsExecSection<Traits>(section)) {
        exec_headers_.push_back(&section);
      }
    }
  }
  std::ranges::sort(reloc_section_dims_, SectionDimensionsElf::SortsBefore);
  SectionDimensionsElf::ResolveOverlaps(&reloc_section_dims_);
  std::ranges::sort(exec_headers_, {},
                    [](const typename Traits::Elf_Shdr* header) {
                      return header->sh_offset;
                    });
}

template <class TraitsT>
void DisassemblerElf<TraitsT>::ParseAndStoreAbs32() {
  if (has_parsed_abs32_) {
    return;
  }
  has_parsed_abs32_ = true;
  ParseAndStoreInterestingSectionHeaders();

  constexpr int kAbs32Width = Traits::kVAWidth;
  DCHECK(abs32_locations_.empty());

  // Read reloc targets to get preliminary abs32 locations.
  std::unique_ptr<ReferenceReader> relocs =
      MakeReadRelocs(0, base::checked_cast<offset_t>(size()));
  for (auto ref = relocs->GetNext(); ref.has_value(); ref = relocs->GetNext()) {
    abs32_locations_.push_back(ref->target);
  }

  std::ranges::sort(abs32_locations_);

  // Abs32 references must have targets translatable to offsets. Remove those
  // that are unable to do so.
  size_t num_untranslatable =
      RemoveUntranslatableAbs32(image_, {Traits::kBitness, kElfImageBase},
                                translator_, &abs32_locations_);
  LOG_IF(WARNING, num_untranslatable) << "Removed " << num_untranslatable
                                      << " untranslatable abs32 references.";

  // Abs32 reference bodies must not overlap. If found, simply remove them.
  size_t num_overlapping =
      RemoveOverlappingAbs32Locations(kAbs32Width, &abs32_locations_);
  LOG_IF(WARNING, num_overlapping)
      << "Removed " << num_overlapping
      << " abs32 references with overlapping bodies.";

  abs32_locations_.shrink_to_fit();
}

template <class TraitsT>
void DisassemblerElf<TraitsT>::ParseAndStoreRel32() {
  if (has_parsed_rel32_) {
    return;
  }
  has_parsed_rel32_ = true;
  ParseAndStoreAbs32();

  for (const typename Traits::Elf_Shdr* section : exec_headers_) {
    ParseExecSection(*section);
  }
  PostProcessRel32();
}

/******** DisassemblerElfIntel ********/

template <class TraitsT>
DisassemblerElfIntel<TraitsT>::DisassemblerElfIntel() = default;

template <class TraitsT>
DisassemblerElfIntel<TraitsT>::~DisassemblerElfIntel() = default;

template <class TraitsT>
std::vector<ReferenceGroup> DisassemblerElfIntel<TraitsT>::MakeReferenceGroups()
    const {
  return {
      {ReferenceTypeTraits{sizeof(TraitsT::Elf_Rel::r_offset), TypeTag(kReloc),
                           PoolTag(kReloc)},
       &DisassemblerElfIntel<TraitsT>::MakeReadRelocs,
       &DisassemblerElfIntel<TraitsT>::MakeWriteRelocs},
      {ReferenceTypeTraits{Traits::kVAWidth, TypeTag(kAbs32), PoolTag(kAbs32)},
       &DisassemblerElfIntel<TraitsT>::MakeReadAbs32,
       &DisassemblerElfIntel<TraitsT>::MakeWriteAbs32},
      // N.B.: Rel32 |width| is 4 bytes, even for x64.
      {ReferenceTypeTraits{4, TypeTag(kRel32), PoolTag(kRel32)},
       &DisassemblerElfIntel<TraitsT>::MakeReadRel32,
       &DisassemblerElfIntel<TraitsT>::MakeWriteRel32}};
}

template <class TraitsT>
void DisassemblerElfIntel<TraitsT>::ParseExecSection(
    const typename TraitsT::Elf_Shdr& section) {
  constexpr int kAbs32Width = Traits::kVAWidth;

  // |this->| is needed to access protected members of templated base class. To
  // reduce noise, use local references for these.
  ConstBufferView& image_ = this->image_;
  const AddressTranslator& translator_ = this->translator_;
  auto& abs32_locations_ = this->abs32_locations_;

  // Range of values was ensured in ParseHeader().
  rva_t start_rva = base::checked_cast<rva_t>(section.sh_addr);
  rva_t end_rva = base::checked_cast<rva_t>(start_rva + section.sh_size);

  AddressTranslator::RvaToOffsetCache target_rva_checker(translator_);

  ConstBufferView region(UNSAFE_TODO(image_.begin() + section.sh_offset),
                         section.sh_size);
  Abs32GapFinder gap_finder(image_, region, abs32_locations_, kAbs32Width);
  typename TraitsT::Rel32FinderUse rel_finder(image_, translator_);
  // Iterate over gaps between abs32 references, to avoid collision.
  while (gap_finder.FindNext()) {
    rel_finder.SetRegion(gap_finder.GetGap());
    while (rel_finder.FindNext()) {
      auto rel32 = rel_finder.GetRel32();
      if (target_rva_checker.IsValid(rel32.target_rva) &&
          (rel32.can_point_outside_section ||
           (start_rva <= rel32.target_rva && rel32.target_rva < end_rva))) {
        rel_finder.Accept();
        rel32_locations_.push_back(rel32.location);
      }
    }
  }
}

template <class TraitsT>
void DisassemblerElfIntel<TraitsT>::PostProcessRel32() {
  rel32_locations_.shrink_to_fit();
  std::ranges::sort(rel32_locations_);
}

template <class TraitsT>
std::unique_ptr<ReferenceReader> DisassemblerElfIntel<TraitsT>::MakeReadAbs32(
    offset_t lo,
    offset_t hi) {
  this->ParseAndStoreAbs32();
  // TODO(huangs): Don't use Abs32RvaExtractorWin32 here; use new class that
  // caters to different ELF architectures.
  Abs32RvaExtractorWin32 abs_rva_extractor(
      this->image_, AbsoluteAddress(TraitsT::kBitness, kElfImageBase),
      this->abs32_locations_, lo, hi);
  return std::make_unique<Abs32ReaderWin32>(std::move(abs_rva_extractor),
                                            this->translator_);
}

template <class TraitsT>
std::unique_ptr<ReferenceWriter> DisassemblerElfIntel<TraitsT>::MakeWriteAbs32(
    MutableBufferView image) {
  return std::make_unique<Abs32WriterWin32>(
      image, AbsoluteAddress(TraitsT::kBitness, kElfImageBase),
      this->translator_);
}

template <class TraitsT>
std::unique_ptr<ReferenceReader> DisassemblerElfIntel<TraitsT>::MakeReadRel32(
    offset_t lo,
    offset_t hi) {
  this->ParseAndStoreRel32();
  return std::make_unique<Rel32ReaderX86>(this->image_, lo, hi,
                                          &rel32_locations_, this->translator_);
}

template <class TraitsT>
std::unique_ptr<ReferenceWriter> DisassemblerElfIntel<TraitsT>::MakeWriteRel32(
    MutableBufferView image) {
  return std::make_unique<Rel32WriterX86>(image, this->translator_);
}

// Explicit instantiation for supported classes.
template class DisassemblerElfIntel<Elf32IntelTraits>;
template class DisassemblerElfIntel<Elf64IntelTraits>;
template bool DisassemblerElf<Elf32IntelTraits>::QuickDetect(
    ConstBufferView image);
template bool DisassemblerElf<Elf64IntelTraits>::QuickDetect(
    ConstBufferView image);

/******** DisassemblerElfArm ********/

template <class TraitsT>
DisassemblerElfArm<TraitsT>::DisassemblerElfArm() = default;

template <class TraitsT>
DisassemblerElfArm<TraitsT>::~DisassemblerElfArm() = default;

template <class TraitsT>
bool DisassemblerElfArm<TraitsT>::IsTargetOffsetInExecSection(
    offset_t offset) const {
  DCHECK(this->has_parsed_section_headers_);
  // Executable sections can appear in large numbers in .o files and in
  // pathological cases. Since this function may be called for each reference
  // candidate, linear search may be too slow (so use binary search).
  return IsTargetOffsetInElfSectionList(this->exec_headers_, offset);
}

template <class TraitsT>
void DisassemblerElfArm<TraitsT>::ParseExecSection(
    const typename TraitsT::Elf_Shdr& section) {
  ConstBufferView& image_ = this->image_;
  const AddressTranslator& translator_ = this->translator_;
  auto& abs32_locations_ = this->abs32_locations_;

  ConstBufferView region(UNSAFE_TODO(image_.begin() + section.sh_offset),
                         section.sh_size);
  Abs32GapFinder gap_finder(image_, region, abs32_locations_, Traits::kVAWidth);
  std::unique_ptr<typename Traits::Rel32FinderUse> rel_finder =
      MakeRel32Finder(section);
  AddressTranslator::RvaToOffsetCache rva_to_offset(translator_);
  while (gap_finder.FindNext()) {
    rel_finder->SetRegion(gap_finder.GetGap());
    while (rel_finder->FindNext()) {
      auto rel32 = rel_finder->GetRel32();
      offset_t target_offset = rva_to_offset.Convert(rel32.target_rva);
      if (target_offset != kInvalidOffset) {
        // For robustness, reject illegal offsets, which can arise from, e.g.,
        // misidentify ARM vs. THUMB2 mode, or even misidentifying data as code!
        if (IsTargetOffsetInExecSection(target_offset)) {
          rel_finder->Accept();
          rel32_locations_table_[rel32.type].push_back(rel32.location);
        }
      }
    }
  }
}

template <class TraitsT>
void DisassemblerElfArm<TraitsT>::PostProcessRel32() {
  for (int type = 0; type < Traits::Rel32Translator::kNumAddrType; ++type) {
    std::ranges::sort(rel32_locations_table_[type]);
    rel32_locations_table_[type].shrink_to_fit();
  }
}

template <class TraitsT>
std::unique_ptr<ReferenceReader> DisassemblerElfArm<TraitsT>::MakeReadAbs32(
    offset_t lo,
    offset_t hi) {
  this->ParseAndStoreAbs32();
  // TODO(huangs): Reconcile the use of Win32-specific classes in ARM code!
  Abs32RvaExtractorWin32 abs_rva_extractor(this->image_,
                                           AbsoluteAddress(Traits::kBitness, 0),
                                           this->abs32_locations_, lo, hi);
  return std::make_unique<Abs32ReaderWin32>(std::move(abs_rva_extractor),
                                            this->translator_);
}

template <class TraitsT>
std::unique_ptr<ReferenceWriter> DisassemblerElfArm<TraitsT>::MakeWriteAbs32(
    MutableBufferView image) {
  return std::make_unique<Abs32WriterWin32>(
      image, AbsoluteAddress(Traits::kBitness, 0), this->translator_);
}

template <class TraitsT>
template <class AddrTraits>
std::unique_ptr<ReferenceReader> DisassemblerElfArm<TraitsT>::MakeReadRel32(
    offset_t lower,
    offset_t upper) {
  static_assert(AddrTraits::kAddrType < TraitsT::Rel32Translator::kNumAddrType,
                "AddrTraits::kAddrType must be backed by "
                "rel32_locations_table_.");
  this->ParseAndStoreRel32();
  return std::make_unique<Rel32ReaderArm<AddrTraits>>(
      this->translator_, this->image_,
      this->rel32_locations_table_[AddrTraits::kAddrType], lower, upper);
}

template <class TraitsT>
template <class AddrTraits>
std::unique_ptr<ReferenceWriter> DisassemblerElfArm<TraitsT>::MakeWriteRel32(
    MutableBufferView image) {
  return std::make_unique<Rel32WriterArm<AddrTraits>>(this->translator_, image);
}

template <class TraitsT>
template <class AddrTraits>
std::unique_ptr<ReferenceMixer> DisassemblerElfArm<TraitsT>::MakeMixRel32(
    ConstBufferView src_image,
    ConstBufferView dst_image) {
  return std::make_unique<Rel32MixerArm<AddrTraits>>(src_image, dst_image);
}

/******** DisassemblerElfAArch32 ********/

DisassemblerElfAArch32::DisassemblerElfAArch32() = default;
DisassemblerElfAArch32::~DisassemblerElfAArch32() = default;

std::vector<ReferenceGroup> DisassemblerElfAArch32::MakeReferenceGroups()
    const {
  return {
      {ReferenceTypeTraits{sizeof(Traits::Elf_Rel::r_offset),
                           TypeTag(AArch32ReferenceType::kReloc),
                           PoolTag(ArmReferencePool::kPoolReloc)},
       &DisassemblerElfAArch32::MakeReadRelocs,
       &DisassemblerElfAArch32::MakeWriteRelocs},
      {ReferenceTypeTraits{Traits::kVAWidth,
                           TypeTag(AArch32ReferenceType::kAbs32),
                           PoolTag(ArmReferencePool::kPoolAbs32)},
       &DisassemblerElfAArch32::MakeReadAbs32,
       &DisassemblerElfAArch32::MakeWriteAbs32},
      {ReferenceTypeTraits{4, TypeTag(AArch32ReferenceType::kRel32_A24),
                           PoolTag(ArmReferencePool::kPoolRel32)},
       &DisassemblerElfAArch32::MakeReadRel32<
           AArch32Rel32Translator::AddrTraitsA24>,
       &DisassemblerElfAArch32::MakeWriteRel32<
           AArch32Rel32Translator::AddrTraitsA24>,
       &DisassemblerElfAArch32::MakeMixRel32<
           AArch32Rel32Translator::AddrTraitsA24>},
      {ReferenceTypeTraits{2, TypeTag(AArch32ReferenceType::kRel32_T8),
                           PoolTag(ArmReferencePool::kPoolRel32)},
       &DisassemblerElfAArch32::MakeReadRel32<
           AArch32Rel32Translator::AddrTraitsT8>,
       &DisassemblerElfAArch32::MakeWriteRel32<
           AArch32Rel32Translator::AddrTraitsT8>,
       &DisassemblerElfAArch32::MakeMixRel32<
           AArch32Rel32Translator::AddrTraitsT8>},
      {ReferenceTypeTraits{2, TypeTag(AArch32ReferenceType::kRel32_T11),
                           PoolTag(ArmReferencePool::kPoolRel32)},
       &DisassemblerElfAArch32::MakeReadRel32<
           AArch32Rel32Translator::AddrTraitsT11>,
       &DisassemblerElfAArch32::MakeWriteRel32<
           AArch32Rel32Translator::AddrTraitsT11>,
       &DisassemblerElfAArch32::MakeMixRel32<
           AArch32Rel32Translator::AddrTraitsT11>},
      {ReferenceTypeTraits{4, TypeTag(AArch32ReferenceType::kRel32_T20),
                           PoolTag(ArmReferencePool::kPoolRel32)},
       &DisassemblerElfAArch32::MakeReadRel32<
           AArch32Rel32Translator::AddrTraitsT20>,
       &DisassemblerElfAArch32::MakeWriteRel32<
           AArch32Rel32Translator::AddrTraitsT20>,
       &DisassemblerElfAArch32::MakeMixRel32<
           AArch32Rel32Translator::AddrTraitsT20>},
      {ReferenceTypeTraits{4, TypeTag(AArch32ReferenceType::kRel32_T24),
                           PoolTag(ArmReferencePool::kPoolRel32)},
       &DisassemblerElfAArch32::MakeReadRel32<
           AArch32Rel32Translator::AddrTraitsT24>,
       &DisassemblerElfAArch32::MakeWriteRel32<
           AArch32Rel32Translator::AddrTraitsT24>,
       &DisassemblerElfAArch32::MakeMixRel32<
           AArch32Rel32Translator::AddrTraitsT24>},
  };
}

std::unique_ptr<DisassemblerElfAArch32::Traits::Rel32FinderUse>
DisassemblerElfAArch32::MakeRel32Finder(
    const typename Traits::Elf_Shdr& section) {
  return std::make_unique<Rel32FinderAArch32>(image_, translator_,
                                              IsExecSectionThumb2(section));
}

bool DisassemblerElfAArch32::IsExecSectionThumb2(
    const typename Traits::Elf_Shdr& section) const {
  // ARM mode requires 4-byte alignment.
  if (section.sh_addr % 4 != 0 || section.sh_size % 4 != 0) {
    return true;
  }
  const uint8_t* first = UNSAFE_TODO(image_.begin() + section.sh_offset);
  const uint8_t* end = UNSAFE_TODO(first + section.sh_size);
  // Each instruction in 32-bit ARM (little-endian) looks like
  //   ?? ?? ?? X?,
  // where X specifies conditional execution. X = 0xE represents AL = "ALways
  // execute", and tends to appear very often. We use this as our main indicator
  // to discern 32-bit ARM mode from THUMB2 mode.
  size_t num = 0;
  size_t den = 0;
  for (const uint8_t* cur = first; cur < end; UNSAFE_TODO(cur += 4)) {
    // |cur[3]| is within bounds because |end - cur| is a multiple of 4.
    uint8_t maybe_cond = UNSAFE_TODO(cur[3]) & 0xF0;
    if (maybe_cond == 0xE0) {
      ++num;
    }
    ++den;
  }

  if (den > 0) {
    LOG(INFO) << "Section scan: " << num << " / " << den << " => "
              << base::StringPrintf("%.2f", num * 100.0 / den) << "%";
  }
  return num < den * kAArch32BitCondAlwaysDensityThreshold;
}

/******** DisassemblerElfAArch64 ********/

DisassemblerElfAArch64::DisassemblerElfAArch64() = default;

DisassemblerElfAArch64::~DisassemblerElfAArch64() = default;

std::vector<ReferenceGroup> DisassemblerElfAArch64::MakeReferenceGroups()
    const {
  return {
      {ReferenceTypeTraits{sizeof(Traits::Elf_Rel::r_offset),
                           TypeTag(AArch64ReferenceType::kReloc),
                           PoolTag(ArmReferencePool::kPoolReloc)},
       &DisassemblerElfAArch64::MakeReadRelocs,
       &DisassemblerElfAArch64::MakeWriteRelocs},
      {ReferenceTypeTraits{Traits::kVAWidth,
                           TypeTag(AArch64ReferenceType::kAbs32),
                           PoolTag(ArmReferencePool::kPoolAbs32)},
       &DisassemblerElfAArch64::MakeReadAbs32,
       &DisassemblerElfAArch64::MakeWriteAbs32},
      {ReferenceTypeTraits{4, TypeTag(AArch64ReferenceType::kRel32_Immd14),
                           PoolTag(ArmReferencePool::kPoolRel32)},
       &DisassemblerElfAArch64::MakeReadRel32<
           AArch64Rel32Translator::AddrTraitsImmd14>,
       &DisassemblerElfAArch64::MakeWriteRel32<
           AArch64Rel32Translator::AddrTraitsImmd14>,
       &DisassemblerElfAArch64::MakeMixRel32<
           AArch64Rel32Translator::AddrTraitsImmd14>},
      {ReferenceTypeTraits{4, TypeTag(AArch64ReferenceType::kRel32_Immd19),
                           PoolTag(ArmReferencePool::kPoolRel32)},
       &DisassemblerElfAArch64::MakeReadRel32<
           AArch64Rel32Translator::AddrTraitsImmd19>,
       &DisassemblerElfAArch64::MakeWriteRel32<
           AArch64Rel32Translator::AddrTraitsImmd19>,
       &DisassemblerElfAArch64::MakeMixRel32<
           AArch64Rel32Translator::AddrTraitsImmd19>},
      {ReferenceTypeTraits{4, TypeTag(AArch64ReferenceType::kRel32_Immd26),
                           PoolTag(ArmReferencePool::kPoolRel32)},
       &DisassemblerElfAArch64::MakeReadRel32<
           AArch64Rel32Translator::AddrTraitsImmd26>,
       &DisassemblerElfAArch64::MakeWriteRel32<
           AArch64Rel32Translator::AddrTraitsImmd26>,
       &DisassemblerElfAArch64::MakeMixRel32<
           AArch64Rel32Translator::AddrTraitsImmd26>},
  };
}

std::unique_ptr<DisassemblerElfAArch64::Traits::Rel32FinderUse>
DisassemblerElfAArch64::MakeRel32Finder(
    const typename Traits::Elf_Shdr& section) {
  return std::make_unique<Rel32FinderAArch64>(image_, translator_);
}

// Explicit instantiation for supported classes.
template class DisassemblerElfArm<ElfAArch32Traits>;
template class DisassemblerElfArm<ElfAArch64Traits>;
template bool DisassemblerElf<ElfAArch32Traits>::QuickDetect(
    ConstBufferView image);
template bool DisassemblerElf<ElfAArch64Traits>::QuickDetect(
    ConstBufferView image);

}  // namespace zucchini
