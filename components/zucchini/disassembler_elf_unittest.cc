// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/zucchini/disassembler_elf.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <array>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "components/zucchini/buffer_view.h"
#include "components/zucchini/disassembler.h"
#include "components/zucchini/image_utils.h"
#include "components/zucchini/test_utils.h"
#include "components/zucchini/type_elf.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace zucchini {

TEST(DisassemblerElfTest, IsTargetOffsetInElfSectionList) {
  // Minimal required fields for IsTargetOffsetInElfSectionList().
  struct FakeElfShdr {
    offset_t sh_offset;
    offset_t sh_size;
  };

  // Calls IsTargetOffsetInElfSectionList() for fixed |sorted_list|, and sweeps
  // offsets in [lo, hi). Renders results into a string consisting of '.' (not
  // in list) and '*' (in list).
  auto test = [&](const std::vector<FakeElfShdr>& sorted_list, offset_t lo,
                  offset_t hi) -> std::string {
    // Ensure |sorted_list| is indeed sorted, without overlaps.
    for (size_t i = 1; i < sorted_list.size(); ++i) {
      if (sorted_list[i].sh_offset <
          sorted_list[i - 1].sh_offset + sorted_list[i - 1].sh_size) {
        return "(Bad input)";
      }
    }
    // The interface to IsTargetOffsetInElfSectionList() takes a list of
    // pointers (since data can be casted from images), so make the conversion.
    std::vector<raw_ptr<const FakeElfShdr>> ptr_list;
    for (const FakeElfShdr& header : sorted_list) {
      ptr_list.push_back(&header);
    }
    std::string result;
    for (offset_t offset = lo; offset < hi; ++offset) {
      result += IsTargetOffsetInElfSectionList(ptr_list, offset) ? '*' : '.';
    }
    return result;
  };

  EXPECT_EQ("..........", test(std::vector<FakeElfShdr>(), 0, 10));
  EXPECT_EQ("*.........", test({{0, 1}}, 0, 10));
  EXPECT_EQ("...*......", test({{3, 1}}, 0, 10));
  EXPECT_EQ("...****...", test({{3, 4}}, 0, 10));
  EXPECT_EQ("...****...", test({{10003, 4}}, 10000, 10010));
  EXPECT_EQ("...********...", test({{3, 4}, {7, 4}}, 0, 14));
  EXPECT_EQ("...****.****...", test({{3, 4}, {8, 4}}, 0, 15));
  EXPECT_EQ("...****..****...", test({{3, 4}, {9, 4}}, 0, 16));
  EXPECT_EQ("..****...*****..", test({{2, 4}, {9, 5}}, 0, 16));
  EXPECT_EQ("...***......***..", test({{3, 3}, {12, 3}}, 0, 17));

  // Many small ranges.
  EXPECT_EQ("..**.**.*.*...*.*.**...**.*.**.*..",  // (Comment strut).
            test({{2, 2},
                  {5, 2},
                  {8, 1},
                  {10, 1},
                  {14, 1},
                  {16, 1},
                  {18, 2},
                  {23, 2},
                  {26, 1},
                  {28, 2},
                  {31, 1}},
                 0, 34));
  EXPECT_EQ("..*****.****.***.**.*..",
            test({{137, 5}, {143, 4}, {148, 3}, {152, 2}, {155, 1}}, 135, 158));
  // Consecutive.
  EXPECT_EQ("..***************..",
            test({{137, 5}, {142, 4}, {146, 3}, {149, 2}, {151, 1}}, 135, 154));
  // Hover around 32 (power of 2).
  EXPECT_EQ("..*******************************..",
            test({{2002, 31}}, 2000, 2035));
  EXPECT_EQ("..********************************..",
            test({{5002, 32}}, 5000, 5036));
  EXPECT_EQ("..*********************************..",
            test({{8002, 33}}, 8000, 8037));
  // Consecutive + small gap.
  EXPECT_EQ(
      "..*****************.***********..",
      test({{9876543, 8}, {9876551, 9}, {9876561, 11}}, 9876541, 9876574));
  // Sample internal of big range.
  EXPECT_EQ("**************************************************",
            test({{100, 1000000}}, 5000, 5050));
  // Sample boundaries of big range.
  EXPECT_EQ(".........................*************************",
            test({{100, 1000000}}, 75, 125));
  EXPECT_EQ("*************************.........................",
            test({{100, 1000000}}, 1000075, 1000125));
  // 1E9 is still good.
  EXPECT_EQ(".....*.....", test({{1000000000, 1}}, 999999995, 1000000006));
}

TEST(DisassemblerElfTest, QuickDetect) {
  std::vector<uint8_t> image_data;
  ConstBufferView image;

  // Empty.
  EXPECT_FALSE(DisassemblerElfX86::QuickDetect(image));
  EXPECT_FALSE(DisassemblerElfX64::QuickDetect(image));

  // Unrelated.
  image_data = ParseHexString("DE AD");
  image = {image_data.data(), image_data.size()};
  EXPECT_FALSE(DisassemblerElfX86::QuickDetect(image));
  EXPECT_FALSE(DisassemblerElfX64::QuickDetect(image));

  // Only Magic.
  image_data = ParseHexString("7F 45 4C 46");
  image = {image_data.data(), image_data.size()};
  EXPECT_FALSE(DisassemblerElfX86::QuickDetect(image));
  EXPECT_FALSE(DisassemblerElfX64::QuickDetect(image));

  // Only identification.
  image_data =
      ParseHexString("7F 45 4C 46 01 01 01 00 00 00 00 00 00 00 00 00");
  image = {image_data.data(), image_data.size()};
  EXPECT_FALSE(DisassemblerElfX86::QuickDetect(image));
  EXPECT_FALSE(DisassemblerElfX64::QuickDetect(image));

  // Large enough, filled with zeros.
  image_data.assign(sizeof(elf::Elf32_Ehdr), 0);
  image = {image_data.data(), image_data.size()};
  EXPECT_FALSE(DisassemblerElfX86::QuickDetect(image));
  EXPECT_FALSE(DisassemblerElfX64::QuickDetect(image));

  // Random.
  std::random_device rd;
  std::mt19937 gen{rd()};
  std::generate(image_data.begin(), image_data.end(), gen);
  image = {image_data.data(), image_data.size()};
  EXPECT_FALSE(DisassemblerElfX86::QuickDetect(image));
  EXPECT_FALSE(DisassemblerElfX64::QuickDetect(image));

  // Typical x86 elf header.
  {
    elf::Elf32_Ehdr header = {};
    auto e_ident =
        ParseHexString("7F 45 4C 46 01 01 01 00 00 00 00 00 00 00 00 00");
    std::ranges::copy(e_ident, header.e_ident);
    header.e_type = elf::ET_EXEC;
    header.e_machine = elf::EM_386;
    header.e_version = 1;
    header.e_shentsize = sizeof(elf::Elf32_Shdr);
    image = {reinterpret_cast<const uint8_t*>(&header), sizeof(header)};
    EXPECT_TRUE(DisassemblerElfX86::QuickDetect(image));
    EXPECT_FALSE(DisassemblerElfX64::QuickDetect(image));
  }

  // Typical x64 elf header.
  {
    elf::Elf64_Ehdr header = {};
    auto e_ident =
        ParseHexString("7F 45 4C 46 02 01 01 00 00 00 00 00 00 00 00 00");
    std::ranges::copy(e_ident, header.e_ident);
    header.e_type = elf::ET_EXEC;
    header.e_machine = elf::EM_X86_64;
    header.e_version = 1;
    header.e_shentsize = sizeof(elf::Elf64_Shdr);
    image = {reinterpret_cast<const uint8_t*>(&header), sizeof(header)};
    EXPECT_FALSE(DisassemblerElfX86::QuickDetect(image));
    EXPECT_TRUE(DisassemblerElfX64::QuickDetect(image));
  }
}

namespace {

std::vector<Reference> ReadAllGroupRefs(Disassembler* disasm,
                                        const ReferenceGroup& group) {
  std::vector<Reference> refs;
  auto reader = group.GetReader(disasm);
  for (auto ref = reader->GetNext(); ref.has_value(); ref = reader->GetNext()) {
    refs.push_back(*ref);
  }
  return refs;
}

template <typename T>
void WritePod(std::vector<uint8_t>* buf, size_t offset, const T& value) {
  ASSERT_LE(offset + sizeof(T), buf->size());
  MutableBufferView(buf->data(), buf->size()).write<T>(offset, value);
}

// Builds a minimal 64-bit ELF image with .text (offset 0x1000, size 0x40),
// .data (offset 0x2000, size 0x10, 1 abs32 pointer to .text+0x20), and
// .rela.dyn (offset 0x2100, 1 relative relocation targeting .data+0).
std::vector<uint8_t> BuildMinimalElf64(elf::MachineArchitecture machine,
                                       uint32_t rel_type,
                                       const std::vector<uint8_t>& text_bytes) {
  constexpr size_t kTextOff = 0x1000;
  constexpr size_t kTextSize = 0x40;
  constexpr size_t kDataOff = 0x2000;
  constexpr size_t kDataSize = 0x10;
  constexpr size_t kRelaOff = 0x2100;
  constexpr size_t kRelaSize = sizeof(elf::Elf64_Rela);
  constexpr size_t kStrtabOff = 0x2200;
  constexpr size_t kShdrOff = 0x2300;
  constexpr size_t kNumSections = 5;
  constexpr size_t kImageSize =
      kShdrOff + kNumSections * sizeof(elf::Elf64_Shdr);

  std::vector<uint8_t> buf(kImageSize, 0);

  elf::Elf64_Ehdr ehdr = {};
  ehdr.e_ident[0] = 0x7F;
  ehdr.e_ident[1] = 'E';
  ehdr.e_ident[2] = 'L';
  ehdr.e_ident[3] = 'F';
  ehdr.e_ident[elf::EI_CLASS] = elf::ELFCLASS64;
  ehdr.e_ident[elf::EI_DATA] = 1;  // ELFDATA2LSB.
  ehdr.e_ident[elf::EI_VERSION] = 1;
  ehdr.e_type = elf::ET_DYN;
  ehdr.e_machine = machine;
  ehdr.e_version = 1;
  ehdr.e_shoff = kShdrOff;
  ehdr.e_ehsize = sizeof(elf::Elf64_Ehdr);
  ehdr.e_phentsize = sizeof(elf::Elf64_Phdr);
  ehdr.e_phnum = 0;
  ehdr.e_shentsize = sizeof(elf::Elf64_Shdr);
  ehdr.e_shnum = kNumSections;
  ehdr.e_shstrndx = 4;
  WritePod(&buf, 0, ehdr);

  // Copy executable instructions into .text.
  EXPECT_LE(text_bytes.size(), kTextSize);
  std::copy(text_bytes.begin(), text_bytes.end(), buf.begin() + kTextOff);

  // Store an abs32 target RVA pointing to .text + 0x20.
  const uint64_t abs32_target = kTextOff + 0x20;
  WritePod(&buf, kDataOff, abs32_target);

  // Store one relative relocation pointing to .data + 0.
  elf::Elf64_Rela rela = {};
  rela.r_offset = kDataOff;
  rela.r_info = rel_type;
  rela.r_addend = 0;
  WritePod(&buf, kRelaOff, rela);

  // Section 0: SHT_NULL (already zeroed).
  // Section 1: .text (ALLOC | EXECINSTR).
  elf::Elf64_Shdr sh_text = {};
  sh_text.sh_type = elf::SHT_PROGBITS;
  sh_text.sh_flags = elf::SHF_ALLOC | elf::SHF_EXECINSTR;
  sh_text.sh_addr = kTextOff;
  sh_text.sh_offset = kTextOff;
  sh_text.sh_size = kTextSize;
  WritePod(&buf, kShdrOff + 1 * sizeof(elf::Elf64_Shdr), sh_text);

  // Section 2: .data (ALLOC | WRITE).
  elf::Elf64_Shdr sh_data = {};
  sh_data.sh_type = elf::SHT_PROGBITS;
  sh_data.sh_flags = elf::SHF_ALLOC | elf::SHF_WRITE;
  sh_data.sh_addr = kDataOff;
  sh_data.sh_offset = kDataOff;
  sh_data.sh_size = kDataSize;
  WritePod(&buf, kShdrOff + 2 * sizeof(elf::Elf64_Shdr), sh_data);

  // Section 3: .rela.dyn (SHT_RELA).
  elf::Elf64_Shdr sh_rela = {};
  sh_rela.sh_type = elf::SHT_RELA;
  sh_rela.sh_flags = elf::SHF_ALLOC;
  sh_rela.sh_addr = kRelaOff;
  sh_rela.sh_offset = kRelaOff;
  sh_rela.sh_size = kRelaSize;
  sh_rela.sh_entsize = sizeof(elf::Elf64_Rela);
  WritePod(&buf, kShdrOff + 3 * sizeof(elf::Elf64_Shdr), sh_rela);

  // Section 4: .shstrtab (1 null byte).
  elf::Elf64_Shdr sh_strtab = {};
  sh_strtab.sh_type = elf::SHT_STRTAB;
  sh_strtab.sh_offset = kStrtabOff;
  sh_strtab.sh_size = 1;
  WritePod(&buf, kShdrOff + 4 * sizeof(elf::Elf64_Shdr), sh_strtab);

  return buf;
}

// Builds three AArch64 branch instructions placed at 0x1000..0x100C in .text
// all targeting 0x1020:
//   0x1000: tbz  x0, #0, +0x20  (Immd14: 0x36000100)
//   0x1004: b.eq +0x1C          (Immd19: 0x540000E0)
//   0x1008: bl   +0x18          (Immd26: 0x94000006)
std::vector<uint8_t> BuildMinimalAArch64Text() {
  std::vector<uint8_t> text(12, 0);
  WritePod(&text, 0, uint32_t{0x36000100U});
  WritePod(&text, 4, uint32_t{0x540000E0U});
  WritePod(&text, 8, uint32_t{0x94000006U});
  return text;
}

}  // namespace

TEST(DisassemblerElfTest, AArch64Rel32AndMix) {
  std::vector<uint8_t> buf = BuildMinimalElf64(
      elf::EM_AARCH64, elf::R_AARCH64_RELATIVE, BuildMinimalAArch64Text());
  ConstBufferView image(buf.data(), buf.size());

  auto disasm = Disassembler::Make<DisassemblerElfAArch64>(image);
  ASSERT_TRUE(disasm);
  const auto groups = disasm->MakeReferenceGroups();
  ASSERT_EQ(groups.size(), size_t{AArch64ReferenceType::kTypeCount});

  EXPECT_EQ(ReadAllGroupRefs(disasm.get(),
                             groups[AArch64ReferenceType::kRel32_Immd14]),
            (std::vector<Reference>{{0x1000U, 0x1020U}}));
  EXPECT_EQ(ReadAllGroupRefs(disasm.get(),
                             groups[AArch64ReferenceType::kRel32_Immd19]),
            (std::vector<Reference>{{0x1004U, 0x1020U}}));
  EXPECT_EQ(ReadAllGroupRefs(disasm.get(),
                             groups[AArch64ReferenceType::kRel32_Immd26]),
            (std::vector<Reference>{{0x1008U, 0x1020U}}));

  // Exercise MakeMixRel32() with distinct src/dst instructions (different
  // opcode/condition/register and displacement) so mixing must combine dst's
  // operation bits with src's displacement payload.
  std::vector<uint8_t> dst_buf = buf;
  //   0x1000: tbnz x1, #0, +0x24 (Immd14: 0x37000121) -> mix yields 0x37000101
  //   0x1004: b.ne +0x20         (Immd19: 0x54000101) -> mix yields 0x540000E1
  //   0x1008: b    +0x1C         (Immd26: 0x14000007) -> mix yields 0x14000006
  WritePod(&dst_buf, 0x1000U, uint32_t{0x37000121U});
  WritePod(&dst_buf, 0x1004U, uint32_t{0x54000101U});
  WritePod(&dst_buf, 0x1008U, uint32_t{0x14000007U});
  ConstBufferView dst_image(dst_buf.data(), dst_buf.size());

  const std::array<offset_t, 3> locs = {0x1000U, 0x1004U, 0x1008U};
  const std::array<size_t, 3> type_indices = {
      AArch64ReferenceType::kRel32_Immd14, AArch64ReferenceType::kRel32_Immd19,
      AArch64ReferenceType::kRel32_Immd26};
  const std::array<uint32_t, 3> expected_mixed = {0x37000101U, 0x540000E1U,
                                                  0x14000006U};
  for (size_t i = 0; i < 3; ++i) {
    auto mixer =
        groups[type_indices[i]].GetMixer(image, dst_image, disasm.get());
    ASSERT_TRUE(mixer);
    ConstBufferView mixed = mixer->Mix(locs[i], locs[i]);
    ASSERT_EQ(mixed.size(), 4U);
    EXPECT_EQ(mixed.read<uint32_t>(0), expected_mixed[i]);
  }
}

TEST(DisassemblerElfTest, AArch64LazyParse) {
  std::vector<uint8_t> buf = BuildMinimalElf64(
      elf::EM_AARCH64, elf::R_AARCH64_RELATIVE, BuildMinimalAArch64Text());
  ConstBufferView image(buf.data(), buf.size());

  // Disassembler 1: read rel32 first (before relocs/abs32) to verify lazy
  // parsing defers work during Make() and triggers prerequisites automatically.
  auto disasm_rel32_first = Disassembler::Make<DisassemblerElfAArch64>(image);
  ASSERT_TRUE(disasm_rel32_first);
  EXPECT_FALSE(disasm_rel32_first->has_parsed_section_headers_for_testing());
  EXPECT_FALSE(disasm_rel32_first->has_parsed_abs32_for_testing());
  EXPECT_FALSE(disasm_rel32_first->has_parsed_rel32_for_testing());
  const auto groups = disasm_rel32_first->MakeReferenceGroups();
  ASSERT_EQ(groups.size(), size_t{AArch64ReferenceType::kTypeCount});

  EXPECT_EQ(ReadAllGroupRefs(disasm_rel32_first.get(),
                             groups[AArch64ReferenceType::kRel32_Immd14]),
            (std::vector<Reference>{{0x1000U, 0x1020U}}));
  EXPECT_TRUE(disasm_rel32_first->has_parsed_section_headers_for_testing());
  EXPECT_TRUE(disasm_rel32_first->has_parsed_abs32_for_testing());
  EXPECT_TRUE(disasm_rel32_first->has_parsed_rel32_for_testing());
  EXPECT_EQ(ReadAllGroupRefs(disasm_rel32_first.get(),
                             groups[AArch64ReferenceType::kRel32_Immd19]),
            (std::vector<Reference>{{0x1004U, 0x1020U}}));
  EXPECT_EQ(ReadAllGroupRefs(disasm_rel32_first.get(),
                             groups[AArch64ReferenceType::kRel32_Immd26]),
            (std::vector<Reference>{{0x1008U, 0x1020U}}));
  EXPECT_EQ(ReadAllGroupRefs(disasm_rel32_first.get(),
                             groups[AArch64ReferenceType::kAbs32]),
            (std::vector<Reference>{{0x2000U, 0x1020U}}));
  EXPECT_EQ(ReadAllGroupRefs(disasm_rel32_first.get(),
                             groups[AArch64ReferenceType::kReloc]),
            (std::vector<Reference>{{0x2100U, 0x2000U}}));

  // Disassembler 2: read abs32 first on a fresh disassembler to exercise
  // DisassemblerElfArm::MakeReadAbs32()'s lazy trigger without parsing rel32.
  auto disasm_abs32_first = Disassembler::Make<DisassemblerElfAArch64>(image);
  ASSERT_TRUE(disasm_abs32_first);
  EXPECT_FALSE(disasm_abs32_first->has_parsed_section_headers_for_testing());
  EXPECT_FALSE(disasm_abs32_first->has_parsed_abs32_for_testing());
  EXPECT_FALSE(disasm_abs32_first->has_parsed_rel32_for_testing());
  EXPECT_EQ(ReadAllGroupRefs(disasm_abs32_first.get(),
                             groups[AArch64ReferenceType::kAbs32]),
            (std::vector<Reference>{{0x2000U, 0x1020U}}));
  EXPECT_TRUE(disasm_abs32_first->has_parsed_section_headers_for_testing());
  EXPECT_TRUE(disasm_abs32_first->has_parsed_abs32_for_testing());
  EXPECT_FALSE(disasm_abs32_first->has_parsed_rel32_for_testing());

  // Disassembler 3: read in forward order (reloc -> abs32 -> rel32) to verify
  // progressive lazy parsing, identical results, and idempotent repeated reads.
  auto disasm_forward = Disassembler::Make<DisassemblerElfAArch64>(image);
  ASSERT_TRUE(disasm_forward);
  EXPECT_EQ(ReadAllGroupRefs(disasm_forward.get(),
                             groups[AArch64ReferenceType::kReloc]),
            (std::vector<Reference>{{0x2100U, 0x2000U}}));
  EXPECT_TRUE(disasm_forward->has_parsed_section_headers_for_testing());
  EXPECT_FALSE(disasm_forward->has_parsed_abs32_for_testing());
  EXPECT_FALSE(disasm_forward->has_parsed_rel32_for_testing());
  for (const auto& group : groups) {
    const auto first = ReadAllGroupRefs(disasm_forward.get(), group);
    const auto second = ReadAllGroupRefs(disasm_forward.get(), group);
    EXPECT_EQ(first, second);
    EXPECT_EQ(first, ReadAllGroupRefs(disasm_rel32_first.get(), group));
  }

  // Verify writers work on a fresh disassembler without triggering any lazy
  // section or reference parsing (matching new_disasm during patch apply).
  std::vector<uint8_t> mutable_buf = buf;
  MutableBufferView mutable_image(mutable_buf.data(), mutable_buf.size());
  auto disasm_write_only = Disassembler::Make<DisassemblerElfAArch64>(
      ConstBufferView(mutable_image));
  ASSERT_TRUE(disasm_write_only);
  EXPECT_FALSE(disasm_write_only->has_parsed_section_headers_for_testing());
  EXPECT_FALSE(disasm_write_only->has_parsed_abs32_for_testing());
  EXPECT_FALSE(disasm_write_only->has_parsed_rel32_for_testing());
  auto bl_writer = groups[AArch64ReferenceType::kRel32_Immd26].GetWriter(
      mutable_image, disasm_write_only.get());
  bl_writer->PutNext({0x1008U, 0x1024U});
  // BL from 0x1008 to 0x1024 is +0x1C (imm26 = 7 -> 0x94000007).
  EXPECT_EQ(mutable_image.read<uint32_t>(0x1008U), 0x94000007U);
  EXPECT_FALSE(disasm_write_only->has_parsed_section_headers_for_testing());
  EXPECT_FALSE(disasm_write_only->has_parsed_abs32_for_testing());
  EXPECT_FALSE(disasm_write_only->has_parsed_rel32_for_testing());
}

TEST(DisassemblerElfTest, AArch64LazyRel32MasksAbs32) {
  // Verify ParseAndStoreRel32() lazily parses abs32 before scanning .text:
  // place an 8-byte abs32 pointer inside .text at 0x1010 whose lower 4 bytes
  // (0x14000004) also decode as an AArch64 `b +0x10` (Immd26 -> 0x1020).
  constexpr uint64_t kTextBaseRva = 0x14000000U;
  std::vector<uint8_t> buf = BuildMinimalElf64(
      elf::EM_AARCH64, elf::R_AARCH64_RELATIVE, BuildMinimalAArch64Text());

  // Update .text sh_addr to kTextBaseRva so 0x14000004 is a valid RVA in
  // .text (offset 0x1004).
  elf::Elf64_Shdr sh_text = {};
  sh_text.sh_type = elf::SHT_PROGBITS;
  sh_text.sh_flags = elf::SHF_ALLOC | elf::SHF_EXECINSTR;
  sh_text.sh_addr = kTextBaseRva;
  sh_text.sh_offset = 0x1000U;
  sh_text.sh_size = 0x40U;
  WritePod(&buf, 0x2300U + 1 * sizeof(elf::Elf64_Shdr), sh_text);
  // Write 0x0000000014000004 at .text + 0x10 (offset 0x1010) and update
  // .data's pointer to target .text + 0x20 under kTextBaseRva.
  WritePod(&buf, 0x1010U, uint64_t{kTextBaseRva + 4U});
  WritePod(&buf, 0x2000U, uint64_t{kTextBaseRva + 0x20U});
  // Point .rela.dyn entry 0 to .text + 0x10 so it is an abs32 in .text.
  elf::Elf64_Rela rela = {};
  rela.r_offset = kTextBaseRva + 0x10U;
  rela.r_info = elf::R_AARCH64_RELATIVE;
  rela.r_addend = 0;
  WritePod(&buf, 0x2100U, rela);

  // Reading kRel32_Immd26 first must mask out 0x1010 via lazy abs32 parsing.
  auto disasm_masked = Disassembler::Make<DisassemblerElfAArch64>(
      ConstBufferView(buf.data(), buf.size()));
  ASSERT_TRUE(disasm_masked);
  const auto groups = disasm_masked->MakeReferenceGroups();
  ASSERT_EQ(groups.size(), size_t{AArch64ReferenceType::kTypeCount});
  EXPECT_EQ(ReadAllGroupRefs(disasm_masked.get(),
                             groups[AArch64ReferenceType::kRel32_Immd26]),
            (std::vector<Reference>{{0x1008U, 0x1020U}}));
  EXPECT_EQ(ReadAllGroupRefs(disasm_masked.get(),
                             groups[AArch64ReferenceType::kAbs32]),
            (std::vector<Reference>{{0x1010U, 0x1004U}}));

  // Control: without that relocation, the same bytes at 0x1010 decode as
  // kRel32_Immd26 -> 0x1020, confirming abs32 masking is what suppressed it.
  rela.r_offset = 0x2000U;
  WritePod(&buf, 0x2100U, rela);
  auto disasm_unmasked = Disassembler::Make<DisassemblerElfAArch64>(
      ConstBufferView(buf.data(), buf.size()));
  ASSERT_TRUE(disasm_unmasked);
  EXPECT_EQ(ReadAllGroupRefs(disasm_unmasked.get(),
                             groups[AArch64ReferenceType::kRel32_Immd26]),
            (std::vector<Reference>{{0x1008U, 0x1020U}, {0x1010U, 0x1020U}}));
}

TEST(DisassemblerElfTest, X64LazyParse) {
  // 0x1000: call +0x1B -> target 0x1005 + 0x1B = 0x1020 (rel32 at 0x1001).
  const std::vector<uint8_t> text = {0xE8, 0x1B, 0x00, 0x00, 0x00};
  std::vector<uint8_t> buf =
      BuildMinimalElf64(elf::EM_X86_64, elf::R_X86_64_RELATIVE, text);
  ConstBufferView image(buf.data(), buf.size());

  auto disasm = Disassembler::Make<DisassemblerElfX64>(image);
  ASSERT_TRUE(disasm);
  EXPECT_FALSE(disasm->has_parsed_section_headers_for_testing());
  EXPECT_FALSE(disasm->has_parsed_abs32_for_testing());
  EXPECT_FALSE(disasm->has_parsed_rel32_for_testing());
  const auto groups = disasm->MakeReferenceGroups();
  ASSERT_EQ(groups.size(), size_t{DisassemblerElfX64::kTypeCount});

  // Read rel32 first, then abs32 and relocs.
  EXPECT_EQ(ReadAllGroupRefs(disasm.get(), groups[DisassemblerElfX64::kRel32]),
            (std::vector<Reference>{{0x1001U, 0x1020U}}));
  EXPECT_TRUE(disasm->has_parsed_section_headers_for_testing());
  EXPECT_TRUE(disasm->has_parsed_abs32_for_testing());
  EXPECT_TRUE(disasm->has_parsed_rel32_for_testing());
  EXPECT_EQ(ReadAllGroupRefs(disasm.get(), groups[DisassemblerElfX64::kAbs32]),
            (std::vector<Reference>{{0x2000U, 0x1020U}}));
  EXPECT_EQ(ReadAllGroupRefs(disasm.get(), groups[DisassemblerElfX64::kReloc]),
            (std::vector<Reference>{{0x2100U, 0x2000U}}));

  // Read abs32 first on a fresh disassembler to exercise
  // DisassemblerElfIntel::MakeReadAbs32()'s lazy trigger without parsing rel32.
  auto disasm_abs32_first = Disassembler::Make<DisassemblerElfX64>(image);
  ASSERT_TRUE(disasm_abs32_first);
  EXPECT_FALSE(disasm_abs32_first->has_parsed_section_headers_for_testing());
  EXPECT_FALSE(disasm_abs32_first->has_parsed_abs32_for_testing());
  EXPECT_FALSE(disasm_abs32_first->has_parsed_rel32_for_testing());
  EXPECT_EQ(ReadAllGroupRefs(disasm_abs32_first.get(),
                             groups[DisassemblerElfX64::kAbs32]),
            (std::vector<Reference>{{0x2000U, 0x1020U}}));
  EXPECT_TRUE(disasm_abs32_first->has_parsed_section_headers_for_testing());
  EXPECT_TRUE(disasm_abs32_first->has_parsed_abs32_for_testing());
  EXPECT_FALSE(disasm_abs32_first->has_parsed_rel32_for_testing());
}

}  // namespace zucchini
