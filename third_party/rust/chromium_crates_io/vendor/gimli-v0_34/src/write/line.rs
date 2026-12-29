use alloc::vec::Vec;
use core::ops::{Deref, DerefMut};

use crate::common::{DebugLineOffset, Encoding, Format, LineEncoding, SectionId};
use crate::constants;
use crate::leb128::write::Leb128;
use crate::write::{
    Address, Error, FnvIndexMap, FnvIndexSet, LineStringId, LineStringTable, Result, Section,
    StringId, StringTable, Writer,
};

/// The number assigned to the first special opcode.
//
// We output all instructions for all DWARF versions, since readers
// should be able to ignore instructions they don't support.
const OPCODE_BASE: u8 = 13;

/// A line number program.
#[derive(Debug, Clone)]
pub struct LineProgram {
    /// True if this line program was created with `LineProgram::none()`.
    none: bool,
    encoding: Encoding,
    line_encoding: LineEncoding,

    /// A list of source directory path names.
    ///
    /// If a path is relative, then the directory is located relative to the working
    /// directory of the compilation unit.
    ///
    /// The first entry is for the working directory of the compilation unit.
    directories: FnvIndexSet<LineString>,

    /// A list of source file entries.
    ///
    /// Each entry has a path name and a directory.
    ///
    /// If a path is a relative, then the file is located relative to the
    /// directory. Otherwise the directory is meaningless.
    ///
    /// Does not include comp_file, even for version >= 5.
    files: FnvIndexMap<(LineString, DirectoryId), FileInfo>,

    /// True if the file entries may have valid timestamps.
    ///
    /// Entries may still have a timestamp of 0 even if this is set.
    /// For version <= 4, this is ignored.
    /// For version 5, this controls whether to emit `DW_LNCT_timestamp`.
    pub file_has_timestamp: bool,

    /// True if the file entries may have valid sizes.
    ///
    /// Entries may still have a size of 0 even if this is set.
    /// For version <= 4, this is ignored.
    /// For version 5, this controls whether to emit `DW_LNCT_size`.
    pub file_has_size: bool,

    /// True if the file entries have valid MD5 checksums.
    ///
    /// For version <= 4, this is ignored.
    /// For version 5, this controls whether to emit `DW_LNCT_MD5`.
    pub file_has_md5: bool,

    /// True if the file entries have embedded source code.
    ///
    /// For version <= 4, this is ignored.
    /// For version 5, this controls whether to emit `DW_LNCT_LLVM_source`.
    pub file_has_source: bool,

    prev_row: LineRow,
    row: LineRow,
    // TODO: this probably should be either rows or sequences instead
    instructions: Vec<LineInstruction>,
    in_sequence: bool,
}

impl LineProgram {
    /// Check if the writer supports the given encoding.
    ///
    /// Returns false if:
    /// - `line_encoding.line_base` > 0.
    /// - `line_encoding.line_base` + `line_encoding.line_range` <= 0.
    /// - `line_encoding.minimum_instruction_length` == 0.
    /// - `line_encoding.maximum_operations_per_instruction` == 0.
    pub fn is_supported_line_encoding(line_encoding: LineEncoding) -> bool {
        // We require that special opcodes be able to encode a line advance of 0.
        // This simplifies the encoding logic. Not strictly necessary, and we
        // could add support for this case if someone actually needed it.
        line_encoding.line_base <= 0
            && i64::from(line_encoding.line_base) + i64::from(line_encoding.line_range) > 0
            && line_encoding.minimum_instruction_length != 0
            && line_encoding.maximum_operations_per_instruction != 0
    }

    /// Create a new `LineProgram`.
    ///
    /// `working_dir` defines the working directory of the compilation unit.
    ///
    /// `source_dir`, `source_file` and `source_file_info` define the first
    /// file entry. `source_dir` may be relative to `working_dir`, and may be
    /// `None` if `source_file` is in `working_dir`. The first file entry
    /// is usually the primary source file.
    ///
    /// The standard specifies that `working_dir` should be the same as the
    /// `DW_AT_comp_dir` attribute of the compilation unit DIE, and the
    /// combination of `source_dir` and `source_file` should be the same
    /// as the `DW_AT_name` attribute of the compilation unit DIE.
    /// However, neither of these are enforced by this library.
    ///
    /// # Panics
    ///
    /// Panics if `Self::is_supported_line_encoding(line_encoding)` is false.
    ///
    /// Panics if `working_dir`, `source_dir`, or `source_file` are empty or
    /// contain a null byte.
    pub fn new(
        encoding: Encoding,
        line_encoding: LineEncoding,
        working_dir: LineString,
        source_dir: Option<LineString>,
        source_file: LineString,
        source_file_info: Option<FileInfo>,
    ) -> LineProgram {
        assert!(Self::is_supported_line_encoding(line_encoding));
        let mut program = LineProgram {
            none: false,
            encoding,
            line_encoding,
            directories: FnvIndexSet::default(),
            files: FnvIndexMap::default(),
            prev_row: LineRow::initial_state(encoding, line_encoding),
            row: LineRow::initial_state(encoding, line_encoding),
            instructions: Vec::new(),
            in_sequence: false,
            file_has_timestamp: false,
            file_has_size: false,
            file_has_md5: false,
            file_has_source: false,
        };
        // For all DWARF versions, directory index 0 is working_dir.
        // For version <= 4, the entry is implicit. We still add
        // it here so that we use it, but we don't emit it.
        let working_dir_id = program.add_directory(working_dir);
        // For DWARF version >= 5, file index 0 is source_file and must exist.
        if encoding.version >= 5 {
            let source_dir_id = match source_dir {
                Some(source_dir) => program.add_directory(source_dir),
                None => working_dir_id,
            };
            program.add_file(source_file, source_dir_id, source_file_info);
        }
        program
    }

    /// Create a new `LineProgram` with no fields set.
    ///
    /// This can be used when the `LineProgram` will not be used.
    ///
    /// You should not attempt to add files or line instructions to
    /// this line program, or write it to the `.debug_line` section.
    pub fn none() -> Self {
        let encoding = Encoding {
            format: Format::Dwarf32,
            version: 2,
            address_size: 0,
        };
        let line_encoding = LineEncoding::default();
        LineProgram {
            none: true,
            encoding,
            line_encoding,
            directories: FnvIndexSet::default(),
            files: FnvIndexMap::default(),
            prev_row: LineRow::initial_state(encoding, line_encoding),
            row: LineRow::initial_state(encoding, line_encoding),
            instructions: Vec::new(),
            in_sequence: false,
            file_has_timestamp: false,
            file_has_size: false,
            file_has_md5: false,
            file_has_source: false,
        }
    }

    /// Return true if this line program was created with `LineProgram::none()`.
    #[inline]
    pub fn is_none(&self) -> bool {
        self.none
    }

    /// Return the encoding parameters for this line program.
    #[inline]
    pub fn encoding(&self) -> Encoding {
        self.encoding
    }

    /// Return the DWARF version for this line program.
    #[inline]
    pub fn version(&self) -> u16 {
        self.encoding.version
    }

    /// Return the address size in bytes for this line program.
    #[inline]
    pub fn address_size(&self) -> u8 {
        self.encoding.address_size
    }

    /// Return the DWARF format for this line program.
    #[inline]
    pub fn format(&self) -> Format {
        self.encoding.format
    }

    /// Return the id for the working directory of the compilation unit.
    #[inline]
    pub fn default_directory(&self) -> DirectoryId {
        DirectoryId(0)
    }

    /// Add a directory entry and return its id.
    ///
    /// If the directory already exists, then return the id of the existing entry.
    ///
    /// If the path is relative, then the directory is located relative to the working
    /// directory of the compilation unit.
    ///
    /// # Panics
    ///
    /// Panics if `directory` is empty or contains a null byte.
    pub fn add_directory(&mut self, directory: LineString) -> DirectoryId {
        if let LineString::String(ref val) = directory {
            // For DWARF version <= 4, directories must not be empty.
            // The first directory isn't emitted so skip the check for it.
            if self.encoding.version <= 4 && !self.directories.is_empty() {
                assert!(!val.is_empty());
            }
            assert!(!val.contains(&0));
        }
        let (index, _) = self.directories.insert_full(directory);
        DirectoryId(index)
    }

    /// Get a reference to a directory entry.
    ///
    /// # Panics
    ///
    /// Panics if `id` is invalid.
    pub fn get_directory(&self, id: DirectoryId) -> &LineString {
        self.directories.get_index(id.0).unwrap()
    }

    /// Add a file entry and return its id.
    ///
    /// If the file already exists, then return the id of the existing entry.
    ///
    /// If the file path is relative, then the file is located relative
    /// to the directory. Otherwise the directory is meaningless, but it
    /// is still used as a key for file entries.
    ///
    /// If `info` is `None`, then new entries are assigned
    /// default information, and existing entries are unmodified.
    ///
    /// If `info` is not `None`, then it is always assigned to the
    /// entry, even if the entry already exists.
    ///
    /// # Panics
    ///
    /// Panics if 'file' is empty or contains a null byte.
    pub fn add_file(
        &mut self,
        file: LineString,
        directory: DirectoryId,
        info: Option<FileInfo>,
    ) -> FileId {
        if let LineString::String(ref val) = file {
            if self.encoding.version <= 4 {
                assert!(!val.is_empty());
            }
            assert!(!val.contains(&0));
        }

        let key = (file, directory);
        let index = if let Some(info) = info {
            let (index, _) = self.files.insert_full(key, info);
            index
        } else {
            let entry = self.files.entry(key);
            let index = entry.index();
            entry.or_default();
            index
        };
        FileId::new(index)
    }

    /// Get an iterator for the files.
    pub fn files(&self) -> impl Iterator<Item = (FileId, &LineString, DirectoryId)> {
        self.files
            .iter()
            .enumerate()
            .map(move |(index, entry)| (FileId::new(index), &(entry.0).0, (entry.0).1))
    }

    /// Get a reference to a file entry.
    ///
    /// # Panics
    ///
    /// Panics if `id` is invalid.
    pub fn get_file(&self, id: FileId) -> (&LineString, DirectoryId) {
        self.files
            .get_index(id.index())
            .map(|entry| (&(entry.0).0, (entry.0).1))
            .unwrap()
    }

    /// Get a reference to the info for a file entry.
    ///
    /// # Panics
    ///
    /// Panics if `id` is invalid.
    pub fn get_file_info(&self, id: FileId) -> &FileInfo {
        self.files
            .get_index(id.index())
            .map(|entry| entry.1)
            .unwrap()
    }

    /// Get a mutable reference to the info for a file entry.
    ///
    /// # Panics
    ///
    /// Panics if `id` is invalid.
    pub fn get_file_info_mut(&mut self, id: FileId) -> &mut FileInfo {
        self.files
            .get_index_mut(id.index())
            .map(|entry| entry.1)
            .unwrap()
    }

    /// Begin a new sequence and set its base address.
    ///
    /// It is not necessary to call this method, since all of the other methods
    /// will automatically begin a sequence if one has not already begun.
    /// However, it may be useful in rare cases where you need to begin a sequence
    /// while optionally setting the address.
    ///
    /// # Panics
    ///
    /// Panics if a sequence has already begun.
    pub fn begin_sequence(&mut self, address: Option<Address>) {
        assert!(!self.in_sequence);
        self.in_sequence = true;
        if let Some(address) = address {
            self.instructions.push(LineInstruction::SetAddress(address));
        }
    }

    /// Set the address for the next row.
    ///
    /// This emits a `DW_LNE_set_address` instruction, which sets the `address`
    /// register and resets the `op_index` register to 0. The `address_offset` and
    /// `op_index` of the current row are reset to 0, and the `address_offset` of
    /// subsequent rows is an offset from this address.
    ///
    /// This begins a sequence if one has not already begun.
    ///
    /// This does not begin a new sequence if one has already begun. Hence, the caller must
    /// ensure that this address is greater than or equal to the address of the previous row.
    pub fn set_address(&mut self, address: Address) {
        self.in_sequence = true;
        self.instructions.push(LineInstruction::SetAddress(address));
        // `DW_LNE_set_address` sets the address and resets the op_index.
        self.prev_row.address_offset = 0;
        self.prev_row.op_index = 0;
        self.row.address_offset = 0;
        self.row.op_index = 0;
    }

    /// End the sequence, and reset the row to its default values.
    ///
    /// The end of the sequence is the address of the first byte after the last
    /// instruction in the sequence. This is given as an offset from the most recent
    /// `set_address`, or the start of the sequence. The `op_index` of the end of the
    /// sequence is 0.
    ///
    /// This will emit a `DW_LNE_end_sequence` instruction even if a sequence has not begun.
    ///
    /// # Panics
    ///
    /// Panics in debug builds if the `address_offset` of the end of the sequence is
    /// before the `address_offset` of the previous row.
    pub fn end_sequence(&mut self, address_offset: u64) {
        self.in_sequence = false;
        self.row.address_offset = address_offset;
        self.row.op_index = 0;
        let op_advance = self.op_advance();
        if op_advance != 0 {
            self.instructions
                .push(LineInstruction::AdvancePc(op_advance));
        }
        self.instructions.push(LineInstruction::EndSequence);
        self.prev_row = LineRow::initial_state(self.encoding, self.line_encoding);
        self.row = LineRow::initial_state(self.encoding, self.line_encoding);
    }

    /// Return true if a sequence has begun.
    #[inline]
    pub fn in_sequence(&self) -> bool {
        self.in_sequence
    }

    /// Returns a reference to the data for the current row.
    #[inline]
    pub fn row(&mut self) -> &mut LineRow {
        &mut self.row
    }

    /// Generates the line number information instructions for the current row.
    ///
    /// After the instructions are generated, it sets `discriminator` to 0, and sets
    /// `basic_block`, `prologue_end`, and `epilogue_begin` to false.
    ///
    /// This begins a sequence if one has not already begun.
    ///
    /// Address/operation advances wrap on overflow, and may result in semantically
    /// invalid output. This won't happen for realistic inputs, and requires that
    /// `(delta address_offset) / minimum_instruction_length * maximum_operations_per_instruction`
    /// does not overflow a `u64`.
    ///
    /// # Panics
    ///
    /// Panics in debug builds if the `address_offset` decreases.
    ///
    /// Panics in debug builds if `op_index` >= `maximum_operations_per_instruction`.
    pub fn generate_row(&mut self) {
        self.in_sequence = true;
        // Output fields that are reset on every row.
        if self.row.discriminator != 0 {
            self.instructions
                .push(LineInstruction::SetDiscriminator(self.row.discriminator));
            self.row.discriminator = 0;
        }
        if self.row.basic_block {
            self.instructions.push(LineInstruction::SetBasicBlock);
            self.row.basic_block = false;
        }
        if self.row.prologue_end {
            self.instructions.push(LineInstruction::SetPrologueEnd);
            self.row.prologue_end = false;
        }
        if self.row.epilogue_begin {
            self.instructions.push(LineInstruction::SetEpilogueBegin);
            self.row.epilogue_begin = false;
        }

        // Output fields that are not reset on every row.
        if self.row.is_statement != self.prev_row.is_statement {
            self.instructions.push(LineInstruction::NegateStatement);
        }
        if self.row.file != self.prev_row.file {
            self.instructions
                .push(LineInstruction::SetFile(self.row.file));
        }
        if self.row.column != self.prev_row.column {
            self.instructions
                .push(LineInstruction::SetColumn(self.row.column));
        }
        if self.row.isa != self.prev_row.isa {
            self.instructions
                .push(LineInstruction::SetIsa(self.row.isa));
        }

        // Advance the line, address, and operation index.
        let line_base = i64::from(self.line_encoding.line_base) as u64;
        let line_range = u64::from(self.line_encoding.line_range);
        // Wrap because this won't overflow for realistic inputs.
        let line_advance = self.row.line.wrapping_sub(self.prev_row.line) as i64;
        let op_advance = self.op_advance();

        // Default to special advances of 0.
        let special_base = u64::from(OPCODE_BASE);
        // TODO: handle lack of special opcodes for 0 line advance
        debug_assert!(Self::is_supported_line_encoding(self.line_encoding));
        let special_default = special_base.wrapping_sub(line_base);
        let mut special = special_default;
        let mut use_special = false;

        if line_advance != 0 {
            let special_line = (line_advance as u64).wrapping_sub(line_base);
            if special_line < line_range.min(256 - special_base) {
                special = special_base + special_line;
                use_special = true;
            } else {
                self.instructions
                    .push(LineInstruction::AdvanceLine(line_advance));
            }
        }

        if op_advance != 0 {
            let max_special_op_advance = (255 - special) / line_range;
            if op_advance <= max_special_op_advance {
                special += op_advance * line_range;
                use_special = true;
            } else {
                // Try using ConstAddPc to save a byte.
                let op_advance_after_const_add = op_advance - (255 - special_base) / line_range;
                if op_advance_after_const_add <= max_special_op_advance {
                    self.instructions.push(LineInstruction::ConstAddPc);
                    special += op_advance_after_const_add * line_range;
                    use_special = true;
                } else {
                    self.instructions
                        .push(LineInstruction::AdvancePc(op_advance));
                }
            }
        }

        if use_special && special != special_default {
            debug_assert!(special >= special_base);
            debug_assert!(special <= 255);
            self.instructions
                .push(LineInstruction::Special(special as u8));
        } else {
            self.instructions.push(LineInstruction::Copy);
        }

        self.prev_row = self.row;
    }

    /// Return the operation advance from the previous row to the current row.
    ///
    /// If needed, emits `DW_LNS_fixed_advance_pc` so that the address advance
    /// is a multiple of `minimum_instruction_length`, and adjusts the returned
    /// operation advance to account for this.
    fn op_advance(&mut self) -> u64 {
        debug_assert!(self.row.address_offset >= self.prev_row.address_offset);
        debug_assert!(
            self.row.op_index < self.line_encoding.maximum_operations_per_instruction.into(),
        );
        let mut address_advance = self
            .row
            .address_offset
            .wrapping_sub(self.prev_row.address_offset);
        let mut prev_op_index = self.prev_row.op_index;
        let mut remainder = 0;
        let minimum_instruction_length = u64::from(self.line_encoding.minimum_instruction_length);
        if minimum_instruction_length != 1 {
            remainder = address_advance % minimum_instruction_length;
            address_advance /= minimum_instruction_length;
        }
        if remainder != 0 || (address_advance == 0 && self.row.op_index < prev_op_index) {
            // This is a hack to solve two problems that are arguably invalid input
            // but which theoretically can occur during convert:
            // - address_advance is not a multiple of minimum_instruction_length
            // - op_index decreased without advancing address
            // Both of these should only happen due to a `DW_LNS_fixed_advance_pc` in
            // the input, so it's fine to solve the problem the same way in the output.
            self.instructions
                .push(LineInstruction::FixedAddPc(remainder as u16));
            prev_op_index = 0;
        }
        address_advance
            .wrapping_mul(self.line_encoding.maximum_operations_per_instruction.into())
            .wrapping_add(self.row.op_index)
            .wrapping_sub(prev_op_index)
    }

    /// Returns true if the line number program has no instructions.
    ///
    /// Does not check the file or directory entries.
    #[inline]
    pub fn is_empty(&self) -> bool {
        self.instructions.is_empty()
    }

    /// Write the line number program to the given section.
    ///
    /// `encoding` contains the encoding parameters of the associated compilation unit.
    /// This is not used for writing the line number program, but is used to check for
    /// compatibility with [`Self::encoding`].
    ///
    /// # Panics
    ///
    /// Panics if `self.is_none()`.
    pub fn write<W: Writer>(
        &self,
        w: &mut DebugLine<W>,
        encoding: Encoding,
        line_strings: &mut LineStringTable,
        strings: &mut StringTable,
    ) -> Result<DebugLineOffset> {
        assert!(!self.is_none());

        // Check that address size matches since there is no reason for it to differ.
        if encoding.address_size != self.address_size() {
            return Err(Error::IncompatibleLineProgramEncoding);
        }

        let offset = w.offset();

        let length_offset = w.write_initial_length(self.format())?;
        let length_base = w.len();

        if self.version() < 2 || self.version() > 5 {
            return Err(Error::UnsupportedVersion(self.version()));
        }
        w.write_u16(self.version())?;

        if self.version() >= 5 {
            w.write_u8(self.address_size())?;
            // Segment selector size.
            w.write_u8(0)?;
        }

        let header_length_offset = w.len();
        w.write_udata(0, self.format().word_size())?;
        let header_length_base = w.len();

        w.write_u8(self.line_encoding.minimum_instruction_length)?;
        if self.version() >= 4 {
            w.write_u8(self.line_encoding.maximum_operations_per_instruction)?;
        } else if self.line_encoding.maximum_operations_per_instruction != 1 {
            return Err(Error::NeedVersion(4));
        };
        w.write_u8(if self.line_encoding.default_is_stmt {
            1
        } else {
            0
        })?;
        w.write_u8(self.line_encoding.line_base as u8)?;
        w.write_u8(self.line_encoding.line_range)?;
        w.write_u8(OPCODE_BASE)?;
        w.write(&[0, 1, 1, 1, 1, 0, 0, 0, 1, 0, 0, 1])?;

        if self.version() <= 4 {
            // The first directory is stored as DW_AT_comp_dir.
            for dir in self.directories.iter().skip(1) {
                dir.write(
                    w,
                    constants::DW_FORM_string,
                    self.encoding,
                    line_strings,
                    strings,
                )?;
            }
            w.write_u8(0)?;

            for ((file, dir), info) in self.files.iter() {
                file.write(
                    w,
                    constants::DW_FORM_string,
                    self.encoding,
                    line_strings,
                    strings,
                )?;
                w.write_uleb128(dir.0 as u64)?;
                w.write_uleb128(info.timestamp)?;
                w.write_uleb128(info.size)?;
            }
            w.write_u8(0)?;
        } else {
            // Directory entry formats (only ever 1).
            w.write_u8(1)?;
            w.write_uleb128(u64::from(constants::DW_LNCT_path.0))?;
            let dir_form = self.directories.get_index(0).unwrap().form();
            w.write_uleb128(dir_form.0.into())?;

            // Directory entries.
            w.write_uleb128(self.directories.len() as u64)?;
            for dir in self.directories.iter() {
                dir.write(w, dir_form, self.encoding, line_strings, strings)?;
            }

            // File name entry formats.
            let count = 2
                + if self.file_has_timestamp { 1 } else { 0 }
                + if self.file_has_size { 1 } else { 0 }
                + if self.file_has_md5 { 1 } else { 0 }
                + if self.file_has_source { 1 } else { 0 };
            w.write_u8(count)?;
            w.write_uleb128(u64::from(constants::DW_LNCT_path.0))?;
            let file_form = (self.files.get_index(0).unwrap().0).0.form();
            w.write_uleb128(file_form.0.into())?;
            w.write_uleb128(u64::from(constants::DW_LNCT_directory_index.0))?;
            w.write_uleb128(constants::DW_FORM_udata.0.into())?;
            if self.file_has_timestamp {
                w.write_uleb128(u64::from(constants::DW_LNCT_timestamp.0))?;
                w.write_uleb128(constants::DW_FORM_udata.0.into())?;
            }
            if self.file_has_size {
                w.write_uleb128(u64::from(constants::DW_LNCT_size.0))?;
                w.write_uleb128(constants::DW_FORM_udata.0.into())?;
            }
            if self.file_has_md5 {
                w.write_uleb128(u64::from(constants::DW_LNCT_MD5.0))?;
                w.write_uleb128(constants::DW_FORM_data16.0.into())?;
            }
            let file_source_form = self
                .files
                .iter()
                .find_map(|file| file.1.source.as_ref().map(LineString::form))
                .unwrap_or(constants::DW_FORM_string);
            if self.file_has_source {
                w.write_uleb128(u64::from(constants::DW_LNCT_LLVM_source.0))?;
                w.write_uleb128(file_source_form.0.into())?;
            }

            // File name entries.
            w.write_uleb128(self.files.len() as u64)?;
            let mut write_file = |file: &LineString, dir: DirectoryId, info: &FileInfo| {
                file.write(w, file_form, self.encoding, line_strings, strings)?;
                w.write_uleb128(dir.0 as u64)?;
                if self.file_has_timestamp {
                    w.write_uleb128(info.timestamp)?;
                }
                if self.file_has_size {
                    w.write_uleb128(info.size)?;
                }
                if self.file_has_md5 {
                    w.write(&info.md5)?;
                }
                if self.file_has_source {
                    if let Some(source) = info.source.as_ref() {
                        source.write(w, file_source_form, self.encoding, line_strings, strings)?;
                    } else {
                        // Create a string to use for files with no source.
                        // Note: An empty DW_LNCT_LLVM_source is interpreted as missing
                        // source code. Included source code should always be
                        // terminated by a "\n" line ending.
                        let source = match file_source_form {
                            constants::DW_FORM_line_strp => {
                                LineString::LineStringRef(line_strings.add([]))
                            }
                            constants::DW_FORM_strp => LineString::StringRef(strings.add([])),
                            _ => LineString::String(Vec::new()),
                        };
                        source.write(w, file_source_form, self.encoding, line_strings, strings)?;
                    }
                }
                Ok(())
            };
            for ((file, dir), info) in self.files.iter() {
                write_file(file, *dir, info)?;
            }
        }

        let header_length = (w.len() - header_length_base) as u64;
        w.write_udata_at(
            header_length_offset,
            header_length,
            self.format().word_size(),
        )?;

        for instruction in &self.instructions {
            instruction.write(w, self.encoding)?;
        }

        let length = (w.len() - length_base) as u64;
        w.write_initial_length_at(length_offset, length, self.format())?;

        Ok(offset)
    }

    pub(crate) fn file_index(&self, id: Option<FileId>) -> Result<u64> {
        match id {
            Some(id) => {
                if self.is_none() {
                    Err(Error::InvalidAttributeValue)
                } else {
                    Ok(id.raw(self.version()))
                }
            }
            None => Ok(0),
        }
    }
}

/// A row in the line number table that corresponds to a machine instruction.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct LineRow {
    /// The offset of the instruction from the start address of the sequence,
    /// or from the address of the most recent [`LineProgram::set_address`].
    pub address_offset: u64,
    /// The index of an operation within a VLIW instruction.
    ///
    /// The index of the first operation is 0.
    /// Set to 0 for non-VLIW instructions.
    ///
    /// Must be less than `LineEncoding::maximum_operations_per_instruction`.
    /// This is checked by a debug assertion in [`LineProgram::generate_row`].
    pub op_index: u64,

    /// The source file corresponding to the instruction.
    pub file: FileId,
    /// The line number within the source file.
    ///
    /// Lines are numbered beginning at 1. Set to 0 if there is no source line.
    pub line: u64,
    /// The column number within the source line.
    ///
    /// Columns are numbered beginning at 1. Set to 0 for the "left edge" of the line.
    pub column: u64,
    /// An additional discriminator used to distinguish between source locations.
    /// This value is assigned arbitrarily by the DWARF producer.
    pub discriminator: u64,

    /// Set to true if the instruction is a recommended breakpoint for a statement.
    pub is_statement: bool,
    /// Set to true if the instruction is the beginning of a basic block.
    pub basic_block: bool,
    /// Set to true if the instruction is a recommended breakpoint at the entry of a
    /// function.
    pub prologue_end: bool,
    /// Set to true if the instruction is a recommended breakpoint prior to the exit of
    /// a function.
    pub epilogue_begin: bool,

    /// The instruction set architecture of the instruction.
    ///
    /// Set to 0 for the default ISA. Other values are defined by the architecture ABI.
    pub isa: u64,
}

impl LineRow {
    /// Return the initial state as specified in the DWARF standard.
    fn initial_state(encoding: Encoding, line_encoding: LineEncoding) -> Self {
        LineRow {
            address_offset: 0,
            op_index: 0,

            file: FileId::initial_state(encoding.version),
            line: 1,
            column: 0,
            discriminator: 0,

            is_statement: line_encoding.default_is_stmt,
            basic_block: false,
            prologue_end: false,
            epilogue_begin: false,

            isa: 0,
        }
    }
}

/// An instruction in a line number program.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum LineInstruction {
    // Special opcodes
    Special(u8),

    // Standard opcodes
    Copy,
    AdvancePc(u64),
    AdvanceLine(i64),
    SetFile(FileId),
    SetColumn(u64),
    NegateStatement,
    SetBasicBlock,
    ConstAddPc,
    FixedAddPc(u16),
    SetPrologueEnd,
    SetEpilogueBegin,
    SetIsa(u64),

    // Extended opcodes
    EndSequence,
    // TODO: this doubles the size of this enum.
    SetAddress(Address),
    // DW_LNE_define_file is not supported.
    SetDiscriminator(u64),
}

impl LineInstruction {
    /// Write the line number instruction to the given section.
    fn write<W: Writer>(self, w: &mut DebugLine<W>, encoding: Encoding) -> Result<()> {
        use self::LineInstruction::*;
        match self {
            Special(val) => w.write_u8(val)?,
            Copy => w.write_u8(constants::DW_LNS_copy.0)?,
            AdvancePc(val) => {
                w.write_u8(constants::DW_LNS_advance_pc.0)?;
                w.write_uleb128(val)?;
            }
            AdvanceLine(val) => {
                w.write_u8(constants::DW_LNS_advance_line.0)?;
                w.write_sleb128(val)?;
            }
            SetFile(val) => {
                w.write_u8(constants::DW_LNS_set_file.0)?;
                w.write_uleb128(val.raw(encoding.version))?;
            }
            SetColumn(val) => {
                w.write_u8(constants::DW_LNS_set_column.0)?;
                w.write_uleb128(val)?;
            }
            NegateStatement => w.write_u8(constants::DW_LNS_negate_stmt.0)?,
            SetBasicBlock => w.write_u8(constants::DW_LNS_set_basic_block.0)?,
            ConstAddPc => w.write_u8(constants::DW_LNS_const_add_pc.0)?,
            FixedAddPc(val) => {
                w.write_u8(constants::DW_LNS_fixed_advance_pc.0)?;
                w.write_u16(val)?;
            }
            SetPrologueEnd => w.write_u8(constants::DW_LNS_set_prologue_end.0)?,
            SetEpilogueBegin => w.write_u8(constants::DW_LNS_set_epilogue_begin.0)?,
            SetIsa(val) => {
                w.write_u8(constants::DW_LNS_set_isa.0)?;
                w.write_uleb128(val)?;
            }
            EndSequence => {
                w.write_u8(0)?;
                w.write_uleb128(1)?;
                w.write_u8(constants::DW_LNE_end_sequence.0)?;
            }
            SetAddress(address) => {
                w.write_u8(0)?;
                w.write_uleb128(1 + u64::from(encoding.address_size))?;
                w.write_u8(constants::DW_LNE_set_address.0)?;
                w.write_address(address, encoding.address_size)?;
            }
            SetDiscriminator(val) => {
                let val = Leb128::unsigned(val);
                w.write_u8(0)?;
                w.write_uleb128(1 + val.len() as u64)?;
                w.write_u8(constants::DW_LNE_set_discriminator.0)?;
                w.write(val.bytes())?;
            }
        }
        Ok(())
    }
}

/// A string value for use in defining paths in line number programs.
#[derive(Debug, Clone, PartialEq, Eq, Hash)]
pub enum LineString {
    /// A slice of bytes representing a string. Must not include null bytes.
    /// Not guaranteed to be UTF-8 or anything like that.
    String(Vec<u8>),

    /// A reference to a string in the `.debug_str` section.
    StringRef(StringId),

    /// A reference to a string in the `.debug_line_str` section.
    LineStringRef(LineStringId),
}

impl LineString {
    /// Create a `LineString` using the normal form for the given encoding.
    pub fn new<T>(val: T, encoding: Encoding, line_strings: &mut LineStringTable) -> Self
    where
        T: Into<Vec<u8>>,
    {
        let val = val.into();
        if encoding.version <= 4 {
            LineString::String(val)
        } else {
            LineString::LineStringRef(line_strings.add(val))
        }
    }

    /// Get a reference to the string data.
    pub fn get<'a>(
        &'a self,
        strings: &'a StringTable,
        line_strings: &'a LineStringTable,
    ) -> &'a [u8] {
        match self {
            LineString::String(val) => val,
            LineString::StringRef(val) => strings.get(*val),
            LineString::LineStringRef(val) => line_strings.get(*val),
        }
    }

    fn form(&self) -> constants::DwForm {
        match *self {
            LineString::String(..) => constants::DW_FORM_string,
            LineString::StringRef(..) => constants::DW_FORM_strp,
            LineString::LineStringRef(..) => constants::DW_FORM_line_strp,
        }
    }

    fn write<W: Writer>(
        &self,
        w: &mut DebugLine<W>,
        form: constants::DwForm,
        encoding: Encoding,
        line_strings: &LineStringTable,
        strings: &StringTable,
    ) -> Result<()> {
        if form != self.form() {
            return Err(Error::LineStringFormMismatch);
        }

        match *self {
            LineString::String(ref val) => {
                if encoding.version <= 4 {
                    debug_assert!(!val.is_empty());
                }
                w.write(val)?;
                w.write_u8(0)?;
            }
            LineString::StringRef(val) => {
                if encoding.version < 5 {
                    return Err(Error::NeedVersion(5));
                }
                w.write_offset(
                    strings.offset(val).0,
                    SectionId::DebugStr,
                    encoding.format.word_size(),
                )?;
            }
            LineString::LineStringRef(val) => {
                if encoding.version < 5 {
                    return Err(Error::NeedVersion(5));
                }
                w.write_offset(
                    line_strings.offset(val).0,
                    SectionId::DebugLineStr,
                    encoding.format.word_size(),
                )?;
            }
        }
        Ok(())
    }
}

/// An identifier for a directory in a `LineProgram`.
///
/// Defaults to the working directory of the compilation unit.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub struct DirectoryId(usize);

// Force FileId access via the methods.
mod id {
    /// An identifier for a file in a `LineProgram`.
    //
    // We internally use a 0-based index for all versions, but
    // emit a 1-based index for DWARF version <= 4.
    #[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
    pub struct FileId(usize);

    impl FileId {
        /// Create a `FileId` given a 0-based index into `LineProgram::files`.
        pub(crate) fn new(index: usize) -> Self {
            FileId(index)
        }

        /// The 0-based index of the file in `LineProgram::files`.
        pub(super) fn index(self) -> usize {
            self.0
        }

        /// The initial state of the file register.
        pub(super) fn initial_state(version: u16) -> Self {
            if version == 5 {
                // For version 5, the files are 0-based and the default file is 1,
                // which is a 0-based index of 1.
                FileId(1)
            } else {
                // For version <= 4, the files are 1-based and the default file is 1,
                // which is a 0-based index of 0.
                // For version >= 6, the files are 0-based and the default file is 0,
                // which is a 0-based index of 0.
                FileId(0)
            }
        }

        /// Convert to a raw value used for writing.
        ///
        /// This converts to a 1-based index for DWARF version <= 4.
        ///
        /// `version` must be for the line program, not the unit.
        pub(crate) fn raw(self, version: u16) -> u64 {
            if version <= 4 {
                self.0 as u64 + 1
            } else {
                self.0 as u64
            }
        }
    }
}
pub use self::id::*;

/// Extra information for file in a `LineProgram`.
#[derive(Debug, Default, Clone, PartialEq, Eq)]
pub struct FileInfo {
    /// The implementation defined timestamp of the last modification of the file,
    /// or 0 if not available.
    pub timestamp: u64,

    /// The size of the file in bytes, or 0 if not available.
    pub size: u64,

    /// A 16-byte MD5 digest of the file contents.
    ///
    /// Only used if version >= 5 and `LineProgram::file_has_md5` is `true`.
    pub md5: [u8; 16],

    /// Optionally some embedded sourcecode.
    ///
    /// Only used if version >= 5 and `LineProgram::file_has_source` is `true`.
    pub source: Option<LineString>,
}

define_section!(
    DebugLine,
    DebugLineOffset,
    "A writable `.debug_line` section."
);

#[cfg(feature = "read")]
pub use convert::*;
#[cfg(feature = "read")]
mod convert {
    use super::*;
    use crate::read::{self, Reader, ReaderAddress};
    use crate::write::{self, ConvertError, ConvertResult};

    /// The result of [`ConvertLineProgram::read_row`].
    #[derive(Debug, PartialEq, Eq)]
    pub enum ConvertLineRow {
        /// The address from a `DW_LNE_set_address` instruction.
        ///
        /// All subsequent rows in the sequence will have their `address_offset`
        /// field set to an offset from this address.
        SetAddress(u64),
        /// A row produced by the line number program.
        Row(LineRow),
        /// The address offset of the end of the sequence.
        EndSequence(u64),
    }

    /// The result of [`ConvertLineProgram::read_sequence`].
    #[derive(Debug, PartialEq, Eq)]
    pub struct ConvertLineSequence {
        /// The address of the first instruction in the given rows.
        ///
        /// This will be `None` if there was no `DW_LNE_set_address` instruction.
        pub start: Option<u64>,
        /// The location of the next instruction after the given rows.
        pub end: ConvertLineSequenceEnd,
        /// The rows in the sequence.
        ///
        /// The `LineRow::address` fields are set to an offset from `Self::start`.
        pub rows: Vec<LineRow>,
    }

    /// The location of the next instruction after a sequence of rows.
    #[derive(Debug, PartialEq, Eq)]
    pub enum ConvertLineSequenceEnd {
        /// An offset in bytes from [`ConvertLineSequence::start`].
        Length(u64),
        /// An address set by a `DW_LNE_set_address` instruction.
        Address(u64),
    }

    /// The state for the conversion of a line number program.
    ///
    /// After calling [`Dwarf::read_line_program`](crate::write::Dwarf::read_line_program),
    /// or [`ConvertUnit::read_line_program`](write::ConvertUnit::read_line_program),
    /// you may call either [`ConvertLineProgram::read_row`] to read the next row, or
    /// [`ConvertLineProgram::read_sequence`] to read a sequence of rows.
    ///
    /// If desired, you may transform the rows that are read. For example, it may be useful
    /// to modify the addresses of the rows to match a corresponding transformation of the
    /// machine instructions.
    ///
    /// Next, you may call [`ConvertLineProgram::set_address`], [`ConvertLineProgram::generate_row`],
    /// [`ConvertLineProgram::end_sequence`] to update the converted line number program.
    ///
    /// Once all rows have been converted, you may call [`ConvertLineProgram::program`] to
    /// obtain the converted program and a mapping for file indices.
    ///
    /// ## Example Usage
    ///
    /// Convert a line program using [`ConvertLineProgram::read_row`].
    ///
    /// ```rust,no_run
    /// use gimli::write::{Address, ConvertLineProgram, ConvertLineRow};
    /// # fn example() -> Result<(), gimli::write::ConvertError> {
    /// #    type Reader = gimli::read::EndianSlice<'static, gimli::LittleEndian>;
    /// #    let from_program: gimli::read::IncompleteLineProgram<Reader> = unimplemented!();
    /// #    let from_dwarf: gimli::read::Dwarf<_> = unimplemented!();
    /// let mut dwarf = gimli::write::Dwarf::new();
    /// // Start the conversion. This will convert the header, directories and files.
    /// let mut convert = dwarf.read_line_program(
    ///     &from_dwarf,
    ///     from_program,
    ///     // Use the original encodings.
    ///     None,
    ///     None,
    /// )?;
    /// // Read and convert each row in the program.
    /// while let Some(row) = convert.read_row()? {
    ///     match row {
    ///         ConvertLineRow::SetAddress(address) => {
    ///             convert.set_address(Address::Constant(address));
    ///         }
    ///         ConvertLineRow::Row(row) => {
    ///             convert.generate_row(row);
    ///         }
    ///         ConvertLineRow::EndSequence(length) => {
    ///             convert.end_sequence(length);
    ///         }
    ///     }
    /// }
    /// if convert.in_sequence() {
    ///    // The sequence was never ended. This is invalid DWARF.
    ///    return Err(gimli::write::ConvertError::MissingLineEndSequence);
    /// }
    /// let (program, files) = convert.program();
    /// # Ok(())
    /// # }
    /// ```
    #[derive(Debug)]
    pub struct ConvertLineProgram<'a, R: Reader> {
        from_dwarf: &'a read::Dwarf<R>,
        from_program: read::IncompleteLineProgram<R>,
        from_row: read::LineRow,
        from_instructions: read::LineInstructions<R>,
        files: Vec<FileId>,
        dirs: Vec<DirectoryId>,
        program: LineProgram,
        line_strings: &'a mut write::LineStringTable,
        #[allow(unused)] // May need LineString::StringRef in future.
        strings: &'a mut write::StringTable,
        /// True if `self.from_row` has been read but not returned yet.
        ///
        /// If `self.address` is set, then it is returned before `self.from_row`.
        pending: bool,
        address: Option<u64>,
        /// True if a row has been returned for the current sequence.
        sequence_started: bool,
    }

    impl<'a, R: Reader + 'a> ConvertLineProgram<'a, R> {
        pub(crate) fn new(
            from_dwarf: &'a read::Dwarf<R>,
            from_program: read::IncompleteLineProgram<R>,
            mut from_comp_name: Option<R>,
            encoding: Option<Encoding>,
            line_encoding: Option<LineEncoding>,
            line_strings: &'a mut write::LineStringTable,
            strings: &'a mut write::StringTable,
        ) -> ConvertResult<Self> {
            let encoding = encoding.unwrap_or(from_program.header().encoding());
            let line_encoding = line_encoding.unwrap_or(from_program.header().line_encoding());

            // Create mappings in case the source has duplicate files or directories.
            let mut dirs = Vec::new();
            let mut files = Vec::new();

            let from_header = from_program.header();

            let working_dir = if let Some(from_working_dir) = from_header.directory(0) {
                Self::convert_string(from_working_dir, from_dwarf, encoding, line_strings)?
            } else if encoding.version <= 4 {
                // This value won't be emitted, but we need to provide something.
                LineString::String(Vec::new())
            } else {
                return Err(ConvertError::MissingCompilationDirectory);
            };

            // `from_comp_name` is only needed for split DWARF version 4.
            if from_header.version() >= 5 {
                from_comp_name = None;
            }
            let (source_dir, source_file) = if let Some(from_comp_name) = from_comp_name {
                (
                    None,
                    LineString::new(from_comp_name.to_slice()?, encoding, line_strings),
                )
            } else if let Some(from_source_file) = from_header.file(0) {
                let dir_index = from_source_file.directory_index();
                let source_dir = if dir_index != 0 {
                    match from_header.directory(dir_index) {
                        Some(from_source_dir) => Some(Self::convert_string(
                            from_source_dir,
                            from_dwarf,
                            encoding,
                            line_strings,
                        )?),
                        None => return Err(ConvertError::InvalidDirectoryIndex),
                    }
                } else {
                    // Source dir matches working dir.
                    None
                };
                let source_file = Self::convert_string(
                    from_source_file.path_name(),
                    from_dwarf,
                    encoding,
                    line_strings,
                )?;
                (source_dir, source_file)
            } else if encoding.version <= 4 {
                // This value won't be emitted, but we need to provide something.
                (None, LineString::String(Vec::new()))
            } else {
                return Err(ConvertError::MissingCompilationName);
            };

            if !LineProgram::is_supported_line_encoding(line_encoding) {
                return Err(ConvertError::InvalidLineBase);
            }
            let mut program = LineProgram::new(
                encoding,
                line_encoding,
                working_dir,
                source_dir,
                source_file,
                None, // We'll set this later if needed when we add the file again.
            );

            if from_header.version() <= 4 {
                // The first directory is implicit.
                dirs.push(DirectoryId(0));
                // A file index of 0 is invalid for version <= 4, but putting
                // something there makes the indexing easier.
                files.push(FileId::new(0));
            }

            for from_attr in from_header.include_directories() {
                let from_dir = Self::convert_header_string(
                    from_attr.clone(),
                    from_dwarf,
                    encoding,
                    line_strings,
                )?;
                dirs.push(program.add_directory(from_dir));
            }

            program.file_has_timestamp = from_header.file_has_timestamp();
            program.file_has_size = from_header.file_has_size();
            program.file_has_md5 = from_header.file_has_md5();
            program.file_has_source = from_header.file_has_source();
            for from_file in from_header.file_names() {
                let (from_name, from_dir, from_info) =
                    Self::convert_file(from_file, from_dwarf, &dirs, encoding, line_strings)?;
                files.push(program.add_file(from_name, from_dir, from_info));
            }

            // We can't use the `from_program.rows()` because that wouldn't let
            // us preserve address relocations.
            let from_row = read::LineRow::new(from_program.header());
            let from_instructions = from_program.header().instructions();
            Ok(ConvertLineProgram {
                from_dwarf,
                from_program,
                from_row,
                from_instructions,
                files,
                dirs,
                program,
                line_strings,
                strings,
                pending: false,
                address: None,
                sequence_started: false,
            })
        }

        fn convert_string(
            from_attr: read::AttributeValue<R>,
            from_dwarf: &read::Dwarf<R>,
            encoding: Encoding,
            line_strings: &mut write::LineStringTable,
        ) -> ConvertResult<LineString> {
            let r = from_dwarf.attr_line_string(from_attr)?;
            Ok(LineString::new(r.to_slice()?, encoding, line_strings))
        }

        fn convert_header_string(
            from_attr: read::AttributeValue<R>,
            from_dwarf: &read::Dwarf<R>,
            encoding: Encoding,
            line_strings: &mut write::LineStringTable,
        ) -> ConvertResult<LineString> {
            let s = Self::convert_string(from_attr, from_dwarf, encoding, line_strings)?;
            // File/directory strings in the header can't be empty for version <= 4.
            if encoding.version <= 4 && matches!(&s, LineString::String(val) if val.is_empty()) {
                // TODO(breaking): better error
                return Err(ConvertError::UnsupportedLineStringForm);
            }
            Ok(s)
        }

        fn convert_file(
            from_file: &read::FileEntry<R>,
            from_dwarf: &read::Dwarf<R>,
            dirs: &[DirectoryId],
            encoding: Encoding,
            line_strings: &mut write::LineStringTable,
        ) -> ConvertResult<(LineString, DirectoryId, Option<FileInfo>)> {
            let from_name = Self::convert_header_string(
                from_file.path_name(),
                from_dwarf,
                encoding,
                line_strings,
            )?;
            let from_dir = from_file.directory_index();
            if from_dir >= dirs.len() as u64 {
                return Err(ConvertError::InvalidDirectoryIndex);
            }
            let from_dir = dirs[from_dir as usize];
            let from_info = Some(FileInfo {
                timestamp: from_file.timestamp(),
                size: from_file.size(),
                md5: *from_file.md5(),
                source: match from_file.source() {
                    Some(source) => Some(Self::convert_string(
                        source,
                        from_dwarf,
                        encoding,
                        line_strings,
                    )?),
                    None => None,
                },
            });
            Ok((from_name, from_dir, from_info))
        }

        /// Read the next row from the source program.
        ///
        /// See [`ConvertLineProgram`] for an example of how to add the row to
        /// the converted program.
        ///
        /// The returned row may not satisfy the requirements of
        /// [`LineProgram::generate_row`], so the caller must check these. Currently
        /// this can only happen for VLIW encodings: [`LineRow::op_index`] may not
        /// satisfy [`LineEncoding::maximum_operations_per_instruction`] if the caller
        /// chose an encoding that differs from the input.
        pub fn read_row(&mut self) -> ConvertResult<Option<ConvertLineRow>> {
            if self.pending {
                return self.convert_pending_row().map(Some);
            }
            self.address = None;
            self.from_row.reset(self.from_program.header());
            while let Some(instruction) = self
                .from_instructions
                .next_instruction(self.from_program.header())?
            {
                match instruction {
                    read::LineInstruction::SetAddress(address) => {
                        // Don't use `from_row.execute` because the address may be a
                        // relocation key instead of a real address (see `Dwarf::from`).
                        // Instead, track addresses as offsets from the `DW_LNE_set_address`.
                        //
                        // We can detect most tombstones like `from_row.execute` would,
                        // but we can't treat an address lower than the previous address
                        // as a tombstone.
                        let address_size = self.from_program.header().address_size();
                        let tombstone = address >= u64::min_tombstone(address_size);
                        self.from_row.set_address_offset(tombstone);
                        if !tombstone {
                            self.address = Some(address);
                        }
                        continue;
                    }
                    read::LineInstruction::DefineFile(ref from_file) => {
                        let (from_name, from_dir, from_info) = Self::convert_file(
                            from_file,
                            self.from_dwarf,
                            &self.dirs,
                            self.program.encoding(),
                            self.line_strings,
                        )?;
                        self.files
                            .push(self.program.add_file(from_name, from_dir, from_info));
                        continue;
                    }
                    _ => {}
                }
                if !self.from_row.execute(instruction, &mut self.from_program)? {
                    // This instruction didn't generate a new row.
                    continue;
                }
                if self.from_row.tombstone() {
                    if self.from_row.end_sequence() && self.sequence_started {
                        // Edge case: the end sequence was after a tombstone
                        // DW_LNE_set_address, but the sequence contains valid rows too.
                        // Generate the end of sequence row in the same way as
                        // `LineRows::next_row`.
                        self.from_row
                            .advance_instruction(self.from_program.header())?;
                        return self.convert_pending_row().map(Some);
                    }
                    // Perform any reset that was required for the tombstone row.
                    // Normally this is done when `read_row` is called again, but for
                    // tombstones we loop immediately.
                    if self.from_row.end_sequence() {
                        self.address = None;
                    }
                    self.from_row.reset(self.from_program.header());
                    continue;
                }
                return self.convert_pending_row().map(Some);
            }
            Ok(None)
        }

        fn convert_pending_row(&mut self) -> ConvertResult<ConvertLineRow> {
            if let Some(address) = self.address.take() {
                self.pending = true;
                Ok(ConvertLineRow::SetAddress(address))
            } else if self.from_row.end_sequence() {
                if self.from_row.op_index() != 0 {
                    // TODO(breaking): better error
                    return Err(ConvertError::MissingLineEndSequence);
                }
                self.pending = false;
                self.sequence_started = false;
                Ok(ConvertLineRow::EndSequence(self.from_row.address()))
            } else {
                self.pending = false;
                self.sequence_started = true;
                Ok(ConvertLineRow::Row(self.convert_row()?))
            }
        }

        fn convert_row(&self) -> ConvertResult<LineRow> {
            Ok(LineRow {
                address_offset: self.from_row.address(),
                op_index: self.from_row.op_index(),
                file: {
                    let file = self.from_row.file_index();
                    if file >= self.files.len() as u64 {
                        return Err(ConvertError::InvalidFileIndex);
                    }
                    if file == 0 && self.from_program.header().version() <= 4 {
                        return Err(ConvertError::InvalidFileIndex);
                    }
                    self.files[file as usize]
                },
                line: match self.from_row.line() {
                    Some(line) => line.get(),
                    None => 0,
                },
                column: match self.from_row.column() {
                    read::ColumnType::LeftEdge => 0,
                    read::ColumnType::Column(val) => val.get(),
                },
                discriminator: self.from_row.discriminator(),
                is_statement: self.from_row.is_stmt(),
                basic_block: self.from_row.basic_block(),
                prologue_end: self.from_row.prologue_end(),
                epilogue_begin: self.from_row.epilogue_begin(),
                isa: self.from_row.isa(),
            })
        }

        /// Read the next sequence from the source program.
        ///
        /// This will read rows in the sequence up to either the end of the sequence,
        /// or the next `DW_LNE_set_address` instruction.
        ///
        /// As for [`ConvertLineProgram::read_row`], the returned rows may not
        /// satisfy the requirements of [`LineProgram::generate_row`] and
        /// [`LineProgram::end_sequence`], so the caller must check these.
        ///
        /// ## Example Usage
        ///
        /// ```rust,no_run
        /// # use gimli::write::{Address, ConvertLineProgram, ConvertLineSequenceEnd};
        /// # fn example<R: gimli::Reader>(mut convert: ConvertLineProgram<R>) -> Result<(), gimli::write::ConvertError> {
        /// // Read and convert each sequence in the program.
        /// while let Some(sequence) = convert.read_sequence()? {
        ///     if let Some(start) = sequence.start {
        ///         convert.set_address(Address::Constant(start));
        ///     }
        ///     for row in sequence.rows {
        ///         convert.generate_row(row);
        ///     }
        ///     if let ConvertLineSequenceEnd::Length(length) = sequence.end {
        ///         convert.end_sequence(length);
        ///     }
        /// }
        /// # Ok(())
        /// # }
        /// ```
        pub fn read_sequence(&mut self) -> ConvertResult<Option<ConvertLineSequence>> {
            let mut start = None;
            let mut rows = Vec::new();
            while let Some(row) = self.read_row()? {
                match row {
                    ConvertLineRow::SetAddress(address) => {
                        if !rows.is_empty() {
                            // `address` is still pending.
                            self.address = Some(address);
                            return Ok(Some(ConvertLineSequence {
                                start,
                                end: ConvertLineSequenceEnd::Address(address),
                                rows,
                            }));
                        }
                        start = Some(address);
                    }
                    ConvertLineRow::Row(row) => {
                        rows.push(row);
                    }
                    ConvertLineRow::EndSequence(length) => {
                        return Ok(Some(ConvertLineSequence {
                            start,
                            end: ConvertLineSequenceEnd::Length(length),
                            rows,
                        }));
                    }
                }
            }
            if !rows.is_empty() {
                return Err(ConvertError::MissingLineEndSequence);
            }
            Ok(None)
        }

        /// Call [`LineProgram::begin_sequence`] for the converted program.
        ///
        /// # Panics
        ///
        /// Has the same panics as [`LineProgram::begin_sequence`].
        pub fn begin_sequence(&mut self, address: Option<Address>) {
            self.program.begin_sequence(address);
        }

        /// Call [`LineProgram::set_address`] for the converted program.
        pub fn set_address(&mut self, address: Address) {
            self.program.set_address(address);
        }

        /// Call [`LineProgram::end_sequence`] for the converted program.
        ///
        /// # Panics
        ///
        /// Has the same panics as [`LineProgram::end_sequence`].
        pub fn end_sequence(&mut self, address_offset: u64) {
            self.program.end_sequence(address_offset);
        }

        /// Return [`LineProgram::in_sequence`] for the converted program.
        pub fn in_sequence(&self) -> bool {
            self.program.in_sequence()
        }

        /// Set the next row and call [`LineProgram::generate_row`] for the converted program.
        ///
        /// # Panics
        ///
        /// Has the same panics as [`LineProgram::generate_row`].
        pub fn generate_row(&mut self, row: LineRow) {
            *self.program.row() = row;
            self.program.generate_row();
        }

        /// Return the program and a mapping from source file index to `FileId`.
        ///
        /// The file index mapping is 0 based, regardless of the DWARF version.
        /// For DWARF version <= 4, the entry at index 0 should not be used.
        pub fn program(self) -> (LineProgram, Vec<FileId>) {
            (self.program, self.files)
        }

        /// Convert the entire program.
        ///
        /// Returns the program and a mapping from source file index to `FileId`,
        /// as for [`ConvertLineProgram::program`].
        ///
        /// See [`Dwarf::from`](crate::write::Dwarf::from) for the meaning of `convert_address`.
        pub fn convert(
            mut self,
            convert_address: &dyn Fn(u64) -> Option<Address>,
        ) -> ConvertResult<(LineProgram, Vec<FileId>)> {
            while let Some(row) = self.read_row()? {
                match row {
                    ConvertLineRow::SetAddress(address) => {
                        let address =
                            convert_address(address).ok_or(ConvertError::InvalidAddress)?;
                        self.set_address(address);
                    }
                    ConvertLineRow::Row(row) => {
                        // `generate_row` expects `address_offset` to not decrease.
                        if row.address_offset < self.program.prev_row.address_offset {
                            // TODO(breaking): better error
                            return Err(ConvertError::InvalidAddress);
                        }
                        // `generate_row` expects valid `op_index`.
                        let encoding = self.program.line_encoding;
                        if row.op_index >= u64::from(encoding.maximum_operations_per_instruction) {
                            return Err(ConvertError::InvalidLineBase);
                        }
                        self.generate_row(row);
                    }
                    ConvertLineRow::EndSequence(length) => {
                        if length < self.program.prev_row.address_offset {
                            // TODO(breaking): better error
                            return Err(ConvertError::InvalidAddress);
                        }
                        self.end_sequence(length);
                    }
                }
            }
            if self.in_sequence() {
                return Err(ConvertError::MissingLineEndSequence);
            }
            Ok(self.program())
        }
    }
}

#[cfg(test)]
#[cfg(feature = "read")]
mod tests {
    use super::*;
    use crate::LittleEndian;
    use crate::read;
    use crate::write::{AttributeValue, Dwarf, EndianVec, Sections, Unit};

    #[test]
    fn test_is_supported_line_encoding() {
        let supported = |f: fn(&mut LineEncoding)| {
            let mut line_encoding = LineEncoding::default();
            f(&mut line_encoding);
            LineProgram::is_supported_line_encoding(line_encoding)
        };
        assert!(supported(|_| {}));
        assert!(!supported(|e| e.line_base = 1));
        assert!(!supported(|e| {
            e.line_base = -5;
            e.line_range = 5;
        }));
        assert!(supported(|e| {
            e.line_base = -128;
            e.line_range = 255;
        }));
        assert!(!supported(|e| e.minimum_instruction_length = 0));
        assert!(!supported(|e| e.maximum_operations_per_instruction = 0));
    }

    #[test]
    fn test_line_program() {
        let dir1 = LineString::String(b"dir1".to_vec());
        let file1 = LineString::String(b"file1".to_vec());
        let dir2 = LineString::String(b"dir2".to_vec());
        let file2 = LineString::String(b"file2".to_vec());

        let mut dwarf = Dwarf::new();

        for &version in &[2, 3, 4, 5] {
            for &address_size in &[4, 8] {
                for &format in &[Format::Dwarf32, Format::Dwarf64] {
                    let encoding = Encoding {
                        format,
                        version,
                        address_size,
                    };
                    let mut program = LineProgram::new(
                        encoding,
                        LineEncoding::default(),
                        dir1.clone(),
                        None,
                        file1.clone(),
                        None,
                    );

                    assert_eq!(&dir1, program.get_directory(program.default_directory()));
                    program.file_has_timestamp = true;
                    program.file_has_size = true;
                    if encoding.version >= 5 {
                        program.file_has_md5 = true;
                    }

                    // Note: Embedded source code is an accepted extension
                    // that will become part of DWARF v6. We're using the LLVM extension
                    // here for v5.
                    if encoding.version >= 5 {
                        program.file_has_source = true;
                    }

                    let dir_id = program.add_directory(dir2.clone());
                    assert_eq!(&dir2, program.get_directory(dir_id));
                    assert_eq!(dir_id, program.add_directory(dir2.clone()));

                    let file_info = FileInfo {
                        timestamp: 1,
                        size: 2,
                        md5: if encoding.version >= 5 {
                            [3; 16]
                        } else {
                            [0; 16]
                        },
                        source: (encoding.version >= 5)
                            .then(|| LineString::String(b"the source code\n".to_vec())),
                    };
                    let file_id = program.add_file(file2.clone(), dir_id, Some(file_info.clone()));
                    assert_eq!((&file2, dir_id), program.get_file(file_id));
                    assert_eq!(file_info, *program.get_file_info(file_id));

                    program.get_file_info_mut(file_id).size = 3;
                    assert_ne!(file_info, *program.get_file_info(file_id));
                    assert_eq!(file_id, program.add_file(file2.clone(), dir_id, None));
                    assert_ne!(file_info, *program.get_file_info(file_id));
                    assert_eq!(
                        file_id,
                        program.add_file(file2.clone(), dir_id, Some(file_info.clone()))
                    );
                    assert_eq!(file_info, *program.get_file_info(file_id));

                    let mut unit = Unit::new(encoding, program);
                    let root = unit.get_mut(unit.root());
                    root.set(
                        constants::DW_AT_comp_dir,
                        AttributeValue::String(b"dir1".to_vec()),
                    );
                    root.set(
                        constants::DW_AT_name,
                        AttributeValue::String(b"file1".to_vec()),
                    );
                    root.set(constants::DW_AT_stmt_list, AttributeValue::LineProgramRef);
                    root.set(
                        constants::DW_AT_decl_file,
                        AttributeValue::FileIndex(Some(file_id)),
                    );

                    dwarf.units.add(unit);
                }
            }
        }

        let mut sections = Sections::new(EndianVec::new(LittleEndian));
        dwarf.write(&mut sections).unwrap();
        let read_dwarf = sections.read(LittleEndian);
        let convert_dwarf =
            Dwarf::from(&read_dwarf, &|address| Some(Address::Constant(address))).unwrap();

        let mut convert_units = convert_dwarf.units.iter();
        for (_, unit) in dwarf.units.iter() {
            let program = &unit.line_program;
            let root = unit.get(unit.root());
            let Some(AttributeValue::FileIndex(Some(file_id))) =
                root.get(constants::DW_AT_decl_file)
            else {
                panic!("missing DW_AT_decl_file");
            };

            let (_, convert_unit) = convert_units.next().unwrap();
            let convert_program = &convert_unit.line_program;
            let convert_root = convert_unit.get(convert_unit.root());
            let Some(AttributeValue::FileIndex(Some(convert_file_id))) =
                convert_root.get(constants::DW_AT_decl_file)
            else {
                panic!("missing DW_AT_decl_file");
            };

            assert_eq!(convert_program.version(), program.version());
            assert_eq!(convert_program.address_size(), program.address_size());
            assert_eq!(convert_program.format(), program.format());

            let (file, dir) = program.get_file(*file_id);
            let (convert_file, convert_dir) = convert_program.get_file(*convert_file_id);
            assert_eq!(
                dwarf.get_line_string(file),
                convert_dwarf.get_line_string(convert_file)
            );
            assert_eq!(
                dwarf.get_line_string(program.get_directory(dir)),
                convert_dwarf.get_line_string(convert_program.get_directory(convert_dir)),
            );
            let info = program.get_file_info(*file_id);
            let convert_info = convert_program.get_file_info(*convert_file_id);
            assert_eq!(info.timestamp, convert_info.timestamp);
            assert_eq!(info.size, convert_info.size);
            assert_eq!(info.md5, convert_info.md5);
            assert_eq!(
                info.source.as_ref().map(|s| dwarf.get_line_string(s)),
                convert_info
                    .source
                    .as_ref()
                    .map(|s| convert_dwarf.get_line_string(s)),
            );
        }
    }

    #[test]
    fn test_line_sequence() {
        let dir1 = &b"dir1"[..];
        let file1 = &b"file1"[..];
        let file2 = &b"file2"[..];

        for &version in &[2, 3, 4, 5] {
            for &address_size in &[4, 8] {
                for &format in &[Format::Dwarf32, Format::Dwarf64] {
                    let encoding = Encoding {
                        format,
                        version,
                        address_size,
                    };
                    let mut program = LineProgram::new(
                        encoding,
                        LineEncoding::default(),
                        LineString::String(dir1.to_vec()),
                        None,
                        LineString::String(file1.to_vec()),
                        None,
                    );
                    let dir_id = program.default_directory();
                    program.add_file(LineString::String(file1.to_vec()), dir_id, None);
                    // Ensure the default file index is valid.
                    program.add_file(LineString::String(file2.to_vec()), dir_id, None);

                    // Test instructions added by sequence related methods.
                    {
                        let mut program = program.clone();
                        let address = Address::Constant(0x12);
                        program.begin_sequence(Some(address));
                        assert_eq!(
                            program.instructions,
                            vec![LineInstruction::SetAddress(address)]
                        );
                    }

                    {
                        let mut program = program.clone();
                        program.begin_sequence(None);
                        assert_eq!(program.instructions, Vec::new());
                    }

                    {
                        let mut program = program.clone();
                        let address = Address::Constant(0x12);
                        program.set_address(address);
                        assert_eq!(
                            program.instructions,
                            vec![LineInstruction::SetAddress(address)]
                        );
                    }

                    {
                        let mut program = program.clone();
                        program.generate_row();
                        assert_eq!(program.instructions, vec![LineInstruction::Copy]);
                    }

                    {
                        let mut program = program.clone();
                        program.end_sequence(0x1234);
                        assert_eq!(
                            program.instructions,
                            vec![
                                LineInstruction::AdvancePc(0x1234),
                                LineInstruction::EndSequence
                            ]
                        );
                    }

                    {
                        let mut program = program.clone();
                        program.end_sequence(0);
                        assert_eq!(program.instructions, vec![LineInstruction::EndSequence]);
                    }

                    // Test conversion of sequences.
                    let mut expected_instructions = Vec::new();
                    let mut sequence_rows = Vec::new();
                    let mut expected_rows = Vec::new();
                    let mut expected_sequences = Vec::new();

                    // Basic sequence.
                    let address = 0x12;
                    let length = 0x1234;

                    expected_rows.push(ConvertLineRow::SetAddress(address));
                    program.begin_sequence(Some(Address::Constant(address)));

                    expected_rows.push(ConvertLineRow::Row(program.row));
                    sequence_rows.push(program.row);
                    program.generate_row();

                    expected_rows.push(ConvertLineRow::EndSequence(length));
                    expected_sequences.push(ConvertLineSequence {
                        start: Some(0x12),
                        end: ConvertLineSequenceEnd::Length(length),
                        rows: core::mem::take(&mut sequence_rows),
                    });
                    program.end_sequence(length);

                    expected_instructions.extend_from_slice(&[
                        LineInstruction::SetAddress(Address::Constant(address)),
                        LineInstruction::Copy,
                        LineInstruction::AdvancePc(length),
                        LineInstruction::EndSequence,
                    ]);

                    // Empty sequence.
                    program.begin_sequence(None);

                    expected_rows.push(ConvertLineRow::EndSequence(0));
                    expected_sequences.push(ConvertLineSequence {
                        start: None,
                        end: ConvertLineSequenceEnd::Length(0),
                        rows: core::mem::take(&mut sequence_rows),
                    });
                    program.end_sequence(0);

                    expected_instructions.extend_from_slice(&[LineInstruction::EndSequence]);

                    // Set address only.
                    expected_rows.push(ConvertLineRow::SetAddress(address));
                    program.begin_sequence(Some(Address::Constant(address)));

                    expected_rows.push(ConvertLineRow::EndSequence(0));
                    expected_sequences.push(ConvertLineSequence {
                        start: Some(address),
                        end: ConvertLineSequenceEnd::Length(0),
                        rows: core::mem::take(&mut sequence_rows),
                    });
                    program.end_sequence(0);

                    expected_instructions.extend_from_slice(&[
                        LineInstruction::SetAddress(Address::Constant(address)),
                        LineInstruction::EndSequence,
                    ]);

                    // Multiple `DW_LNE_set_address` with address advances.
                    // Offsets are relative to the most recent `DW_LNE_set_address`.
                    let address1 = 0x12;
                    let address2 = 0x100;
                    let offset1 = 0x30;
                    let offset2 = 0x30;

                    expected_rows.push(ConvertLineRow::SetAddress(address1));
                    program.set_address(Address::Constant(address1));

                    program.row().address_offset = offset1;
                    expected_rows.push(ConvertLineRow::Row(program.row));
                    sequence_rows.push(program.row);
                    program.generate_row();

                    expected_rows.push(ConvertLineRow::SetAddress(address2));
                    expected_sequences.push(ConvertLineSequence {
                        start: Some(address1),
                        end: ConvertLineSequenceEnd::Address(address2),
                        rows: core::mem::take(&mut sequence_rows),
                    });
                    program.set_address(Address::Constant(address2));

                    program.row().address_offset = offset2;
                    expected_rows.push(ConvertLineRow::Row(program.row));
                    sequence_rows.push(program.row);
                    program.generate_row();

                    expected_rows.push(ConvertLineRow::EndSequence(length));
                    expected_sequences.push(ConvertLineSequence {
                        start: Some(address2),
                        end: ConvertLineSequenceEnd::Length(length),
                        rows: core::mem::take(&mut sequence_rows),
                    });
                    program.end_sequence(length);

                    expected_instructions.extend_from_slice(&[
                        LineInstruction::SetAddress(Address::Constant(address1)),
                        LineInstruction::AdvancePc(offset1),
                        LineInstruction::Copy,
                        LineInstruction::SetAddress(Address::Constant(address2)),
                        LineInstruction::AdvancePc(offset2),
                        LineInstruction::Copy,
                        LineInstruction::AdvancePc(length - offset2),
                        LineInstruction::EndSequence,
                    ]);

                    // Tombstone sequence, nothing expected.
                    let tombstone = !0u64 >> (64 - address_size * 8);
                    program.begin_sequence(Some(Address::Constant(tombstone)));
                    program.generate_row();
                    program.end_sequence(length);

                    // Tombstone after valid rows.
                    expected_rows.push(ConvertLineRow::SetAddress(address));
                    program.begin_sequence(Some(Address::Constant(address)));

                    expected_rows.push(ConvertLineRow::Row(program.row));
                    sequence_rows.push(program.row);
                    program.generate_row();

                    program.set_address(Address::Constant(tombstone));
                    program.generate_row();

                    expected_rows.push(ConvertLineRow::EndSequence(1));
                    expected_sequences.push(ConvertLineSequence {
                        start: Some(address),
                        end: ConvertLineSequenceEnd::Length(1),
                        rows: core::mem::take(&mut sequence_rows),
                    });
                    program.end_sequence(length);

                    expected_instructions.extend_from_slice(&[
                        LineInstruction::SetAddress(Address::Constant(address)),
                        LineInstruction::Copy,
                        LineInstruction::AdvancePc(1),
                        LineInstruction::EndSequence,
                    ]);

                    // Tombstone between valid rows.
                    let address1 = 0x12;
                    let address2 = 0x34;

                    expected_rows.push(ConvertLineRow::SetAddress(address1));
                    program.set_address(Address::Constant(address1));

                    expected_rows.push(ConvertLineRow::Row(program.row));
                    sequence_rows.push(program.row);
                    program.generate_row();

                    program.set_address(Address::Constant(tombstone));
                    program.generate_row();

                    expected_rows.push(ConvertLineRow::SetAddress(address2));
                    expected_sequences.push(ConvertLineSequence {
                        start: Some(address1),
                        end: ConvertLineSequenceEnd::Address(address2),
                        rows: core::mem::take(&mut sequence_rows),
                    });
                    program.set_address(Address::Constant(address2));

                    expected_rows.push(ConvertLineRow::Row(program.row));
                    sequence_rows.push(program.row);
                    program.generate_row();

                    expected_rows.push(ConvertLineRow::EndSequence(length));
                    expected_sequences.push(ConvertLineSequence {
                        start: Some(address2),
                        end: ConvertLineSequenceEnd::Length(length),
                        rows: core::mem::take(&mut sequence_rows),
                    });
                    program.end_sequence(length);

                    expected_instructions.extend_from_slice(&[
                        LineInstruction::SetAddress(Address::Constant(address1)),
                        LineInstruction::Copy,
                        LineInstruction::SetAddress(Address::Constant(address2)),
                        LineInstruction::Copy,
                        LineInstruction::AdvancePc(length),
                        LineInstruction::EndSequence,
                    ]);

                    // No `DW_LNE_set_address`.
                    expected_rows.push(ConvertLineRow::Row(program.row));
                    sequence_rows.push(program.row);
                    program.generate_row();

                    expected_rows.push(ConvertLineRow::EndSequence(length));
                    expected_sequences.push(ConvertLineSequence {
                        start: None,
                        end: ConvertLineSequenceEnd::Length(length),
                        rows: core::mem::take(&mut sequence_rows),
                    });
                    program.end_sequence(length);

                    expected_instructions.extend_from_slice(&[
                        LineInstruction::Copy,
                        LineInstruction::AdvancePc(length),
                        LineInstruction::EndSequence,
                    ]);

                    // Write the DWARF.
                    let mut unit = Unit::new(encoding, program);
                    let root = unit.get_mut(unit.root());
                    root.set(constants::DW_AT_stmt_list, AttributeValue::LineProgramRef);
                    let mut dwarf = Dwarf::new();
                    dwarf.units.add(unit);
                    let mut sections = Sections::new(EndianVec::new(LittleEndian));
                    dwarf.write(&mut sections).unwrap();

                    // Read the DWARF.
                    let read_dwarf = sections.read(LittleEndian);
                    let read_unit_header = read_dwarf.units().next().unwrap().unwrap();
                    let read_unit = read_dwarf.unit(read_unit_header).unwrap();
                    let read_program = &read_unit.line_program.unwrap();

                    // Test LineProgram::from.
                    let convert_dwarf =
                        Dwarf::from(&read_dwarf, &|address| Some(Address::Constant(address)))
                            .unwrap();
                    let convert_unit = convert_dwarf.units.iter().next().unwrap().1;
                    let convert_program = &convert_unit.line_program;
                    assert_eq!(convert_program.instructions, expected_instructions);

                    // Test ConvertLineProgram::read_row.
                    let mut convert_line_strings = LineStringTable::default();
                    let mut convert_strings = StringTable::default();
                    let mut convert_line = ConvertLineProgram::new(
                        &read_dwarf,
                        read_program.clone(),
                        None,
                        None,
                        None,
                        &mut convert_line_strings,
                        &mut convert_strings,
                    )
                    .unwrap();
                    let mut convert_rows = Vec::new();
                    while let Some(convert_row) = convert_line.read_row().unwrap() {
                        convert_rows.push(convert_row);
                    }
                    assert_eq!(convert_rows, expected_rows);

                    // Test ConvertLineProgram::read_sequence.
                    let mut convert_line_strings = LineStringTable::default();
                    let mut convert_strings = StringTable::default();
                    let mut convert_line = ConvertLineProgram::new(
                        &read_dwarf,
                        read_program.clone(),
                        None,
                        None,
                        None,
                        &mut convert_line_strings,
                        &mut convert_strings,
                    )
                    .unwrap();
                    let mut convert_sequences = Vec::new();
                    while let Some(convert_sequence) = convert_line.read_sequence().unwrap() {
                        convert_sequences.push(convert_sequence);
                    }
                    assert_eq!(convert_sequences, expected_sequences);
                }
            }
        }
    }

    #[test]
    fn test_line_row() {
        let dir1 = &b"dir1"[..];
        let file1 = &b"file1"[..];
        let file2 = &b"file2"[..];

        for &version in &[2, 3, 4, 5] {
            for &address_size in &[4, 8] {
                for &format in &[Format::Dwarf32, Format::Dwarf64] {
                    let encoding = Encoding {
                        format,
                        version,
                        address_size,
                    };
                    let line_base = -5;
                    let line_range = 14;
                    let neg_line_base = (-line_base) as u8;
                    let mut program = LineProgram::new(
                        encoding,
                        LineEncoding {
                            line_base,
                            line_range,
                            ..Default::default()
                        },
                        LineString::String(dir1.to_vec()),
                        None,
                        LineString::String(file1.to_vec()),
                        None,
                    );
                    let dir_id = program.default_directory();
                    let file1_id =
                        program.add_file(LineString::String(file1.to_vec()), dir_id, None);
                    let file2_id =
                        program.add_file(LineString::String(file2.to_vec()), dir_id, None);

                    // Create a base program.
                    program.row.line = 0x1000;
                    program.generate_row();
                    let base_row = program.row;
                    let base_instructions = program.instructions.clone();

                    // Create test cases.
                    let mut tests = Vec::new();

                    let row = base_row;
                    tests.push((row, vec![LineInstruction::Copy]));

                    let mut row = base_row;
                    row.line -= u64::from(neg_line_base);
                    tests.push((row, vec![LineInstruction::Special(OPCODE_BASE)]));

                    let mut row = base_row;
                    row.line += u64::from(line_range) - 1;
                    row.line -= u64::from(neg_line_base);
                    tests.push((
                        row,
                        vec![LineInstruction::Special(OPCODE_BASE + line_range - 1)],
                    ));

                    let mut row = base_row;
                    row.line += u64::from(line_range);
                    row.line -= u64::from(neg_line_base);
                    tests.push((
                        row,
                        vec![
                            LineInstruction::AdvanceLine(i64::from(line_range - neg_line_base)),
                            LineInstruction::Copy,
                        ],
                    ));

                    let mut row = base_row;
                    row.address_offset = 1;
                    row.line -= u64::from(neg_line_base);
                    tests.push((
                        row,
                        vec![LineInstruction::Special(OPCODE_BASE + line_range)],
                    ));

                    let op_range = (255 - OPCODE_BASE) / line_range;
                    let mut row = base_row;
                    row.address_offset = u64::from(op_range);
                    row.line -= u64::from(neg_line_base);
                    tests.push((
                        row,
                        vec![LineInstruction::Special(
                            OPCODE_BASE + op_range * line_range,
                        )],
                    ));

                    let mut row = base_row;
                    row.address_offset = u64::from(op_range);
                    row.line += u64::from(255 - OPCODE_BASE - op_range * line_range);
                    row.line -= u64::from(neg_line_base);
                    tests.push((row, vec![LineInstruction::Special(255)]));

                    let mut row = base_row;
                    row.address_offset = u64::from(op_range);
                    row.line += u64::from(255 - OPCODE_BASE - op_range * line_range) + 1;
                    row.line -= u64::from(neg_line_base);
                    tests.push((
                        row,
                        vec![LineInstruction::ConstAddPc, LineInstruction::Copy],
                    ));

                    let mut row = base_row;
                    row.address_offset = u64::from(op_range);
                    row.line += u64::from(255 - OPCODE_BASE - op_range * line_range) + 2;
                    row.line -= u64::from(neg_line_base);
                    tests.push((
                        row,
                        vec![
                            LineInstruction::ConstAddPc,
                            LineInstruction::Special(OPCODE_BASE + 6),
                        ],
                    ));

                    let mut row = base_row;
                    row.address_offset = u64::from(op_range) * 2;
                    row.line += u64::from(255 - OPCODE_BASE - op_range * line_range);
                    row.line -= u64::from(neg_line_base);
                    tests.push((
                        row,
                        vec![LineInstruction::ConstAddPc, LineInstruction::Special(255)],
                    ));

                    let mut row = base_row;
                    row.address_offset = u64::from(op_range) * 2;
                    row.line += u64::from(255 - OPCODE_BASE - op_range * line_range) + 1;
                    row.line -= u64::from(neg_line_base);
                    tests.push((
                        row,
                        vec![
                            LineInstruction::AdvancePc(row.address_offset),
                            LineInstruction::Copy,
                        ],
                    ));

                    let mut row = base_row;
                    row.address_offset = u64::from(op_range) * 2;
                    row.line += u64::from(255 - OPCODE_BASE - op_range * line_range) + 2;
                    row.line -= u64::from(neg_line_base);
                    tests.push((
                        row,
                        vec![
                            LineInstruction::AdvancePc(row.address_offset),
                            LineInstruction::Special(OPCODE_BASE + 6),
                        ],
                    ));

                    let mut row = base_row;
                    row.address_offset = 0x1234;
                    tests.push((
                        row,
                        vec![LineInstruction::AdvancePc(0x1234), LineInstruction::Copy],
                    ));

                    if address_size == 8 {
                        let mut row = base_row;
                        // Large enough that `op_advance * line_range` overflows.
                        // Resulting offset is only valid for 8-byte addresses.
                        row.address_offset = u64::MAX / u64::from(line_range) + 1;
                        tests.push((
                            row,
                            vec![
                                LineInstruction::AdvancePc(row.address_offset),
                                LineInstruction::Copy,
                            ],
                        ));
                    }

                    let mut row = base_row;
                    row.line += 0x1234;
                    tests.push((
                        row,
                        vec![LineInstruction::AdvanceLine(0x1234), LineInstruction::Copy],
                    ));

                    let mut row = base_row;
                    row.file = file1_id;
                    if version == 5 {
                        // Version 5 is 0-based, but the default file is 1, so this row
                        // will need to set the file.
                        tests.push((
                            row,
                            vec![LineInstruction::SetFile(file1_id), LineInstruction::Copy],
                        ));
                    } else {
                        // This is the first file, so normally this is already the default.
                        tests.push((row, vec![LineInstruction::Copy]));
                    }

                    let mut row = base_row;
                    row.file = file2_id;
                    if version == 5 {
                        tests.push((row, vec![LineInstruction::Copy]));
                    } else {
                        tests.push((
                            row,
                            vec![LineInstruction::SetFile(file2_id), LineInstruction::Copy],
                        ));
                    }

                    let mut row = base_row;
                    row.column = 0x1234;
                    tests.push((
                        row,
                        vec![LineInstruction::SetColumn(0x1234), LineInstruction::Copy],
                    ));

                    let mut row = base_row;
                    row.discriminator = 0x1234;
                    tests.push((
                        row,
                        vec![
                            LineInstruction::SetDiscriminator(0x1234),
                            LineInstruction::Copy,
                        ],
                    ));

                    let mut row = base_row;
                    row.is_statement = !row.is_statement;
                    tests.push((
                        row,
                        vec![LineInstruction::NegateStatement, LineInstruction::Copy],
                    ));

                    let mut row = base_row;
                    row.basic_block = true;
                    tests.push((
                        row,
                        vec![LineInstruction::SetBasicBlock, LineInstruction::Copy],
                    ));

                    let mut row = base_row;
                    row.prologue_end = true;
                    tests.push((
                        row,
                        vec![LineInstruction::SetPrologueEnd, LineInstruction::Copy],
                    ));

                    let mut row = base_row;
                    row.epilogue_begin = true;
                    tests.push((
                        row,
                        vec![LineInstruction::SetEpilogueBegin, LineInstruction::Copy],
                    ));

                    let mut row = base_row;
                    row.isa = 0x1234;
                    tests.push((
                        row,
                        vec![LineInstruction::SetIsa(0x1234), LineInstruction::Copy],
                    ));

                    for test in tests {
                        // Test generate_row().
                        let mut program = program.clone();
                        program.row = test.0;
                        program.generate_row();
                        program.end_sequence(test.0.address_offset);
                        assert_eq!(
                            &program.instructions
                                [base_instructions.len()..program.instructions.len() - 1],
                            &test.1[..]
                        );
                        assert_eq!(
                            program.instructions.last(),
                            Some(&LineInstruction::EndSequence)
                        );

                        // Test LineProgram::from().
                        let mut unit = Unit::new(encoding, program);
                        let root = unit.get_mut(unit.root());
                        root.set(constants::DW_AT_stmt_list, AttributeValue::LineProgramRef);

                        let mut dwarf = Dwarf::new();
                        dwarf.units.add(unit);

                        let mut sections = Sections::new(EndianVec::new(LittleEndian));
                        dwarf.write(&mut sections).unwrap();
                        let read_dwarf = sections.read(LittleEndian);

                        let convert_dwarf =
                            Dwarf::from(&read_dwarf, &|address| Some(Address::Constant(address)))
                                .unwrap();
                        let convert_unit = convert_dwarf.units.iter().next().unwrap().1;
                        let convert_program = &convert_unit.line_program;

                        assert_eq!(
                            &convert_program.instructions
                                [base_instructions.len()..convert_program.instructions.len() - 1],
                            &test.1[..]
                        );
                        assert_eq!(
                            convert_program.instructions.last(),
                            Some(&LineInstruction::EndSequence)
                        );
                    }
                }
            }
        }
    }

    #[test]
    fn test_line_instruction() {
        let dir1 = &b"dir1"[..];
        let file1 = &b"file1"[..];

        for &version in &[2, 3, 4, 5] {
            for &address_size in &[4, 8] {
                for &format in &[Format::Dwarf32, Format::Dwarf64] {
                    let encoding = Encoding {
                        format,
                        version,
                        address_size,
                    };
                    let mut program = LineProgram::new(
                        encoding,
                        LineEncoding::default(),
                        LineString::String(dir1.to_vec()),
                        None,
                        LineString::String(file1.to_vec()),
                        None,
                    );
                    let dir_id = program.default_directory();
                    let file_id =
                        program.add_file(LineString::String(file1.to_vec()), dir_id, None);

                    for (inst, expect_inst) in &[
                        (
                            LineInstruction::Special(OPCODE_BASE),
                            read::LineInstruction::Special(OPCODE_BASE),
                        ),
                        (
                            LineInstruction::Special(255),
                            read::LineInstruction::Special(255),
                        ),
                        (LineInstruction::Copy, read::LineInstruction::Copy),
                        (
                            LineInstruction::AdvancePc(0x12),
                            read::LineInstruction::AdvancePc(0x12),
                        ),
                        (
                            LineInstruction::AdvanceLine(0x12),
                            read::LineInstruction::AdvanceLine(0x12),
                        ),
                        (
                            LineInstruction::SetFile(file_id),
                            read::LineInstruction::SetFile(file_id.raw(encoding.version)),
                        ),
                        (
                            LineInstruction::SetColumn(0x12),
                            read::LineInstruction::SetColumn(0x12),
                        ),
                        (
                            LineInstruction::NegateStatement,
                            read::LineInstruction::NegateStatement,
                        ),
                        (
                            LineInstruction::SetBasicBlock,
                            read::LineInstruction::SetBasicBlock,
                        ),
                        (
                            LineInstruction::ConstAddPc,
                            read::LineInstruction::ConstAddPc,
                        ),
                        (
                            LineInstruction::FixedAddPc(0x1234),
                            read::LineInstruction::FixedAddPc(0x1234),
                        ),
                        (
                            LineInstruction::SetPrologueEnd,
                            read::LineInstruction::SetPrologueEnd,
                        ),
                        (
                            LineInstruction::SetEpilogueBegin,
                            read::LineInstruction::SetEpilogueBegin,
                        ),
                        (
                            LineInstruction::SetIsa(0x12),
                            read::LineInstruction::SetIsa(0x12),
                        ),
                        (
                            LineInstruction::EndSequence,
                            read::LineInstruction::EndSequence,
                        ),
                        (
                            LineInstruction::SetAddress(Address::Constant(0x12)),
                            read::LineInstruction::SetAddress(0x12),
                        ),
                        (
                            LineInstruction::SetDiscriminator(0x12),
                            read::LineInstruction::SetDiscriminator(0x12),
                        ),
                    ][..]
                    {
                        let mut program = program.clone();
                        program.instructions.push(*inst);

                        let mut unit = Unit::new(encoding, program);
                        let root = unit.get_mut(unit.root());
                        root.set(constants::DW_AT_stmt_list, AttributeValue::LineProgramRef);

                        let mut dwarf = Dwarf::new();
                        dwarf.units.add(unit);
                        let mut sections = Sections::new(EndianVec::new(LittleEndian));
                        dwarf.write(&mut sections).unwrap();

                        let read_dwarf = sections.read(LittleEndian);
                        let read_unit_header = read_dwarf.units().next().unwrap().unwrap();
                        let read_unit = read_dwarf.unit(read_unit_header).unwrap();
                        let read_unit = read_unit.unit_ref(&read_dwarf);
                        let read_header = read_unit.line_program.as_ref().unwrap().header();
                        let mut read_insts = read_header.instructions();
                        assert_eq!(
                            *expect_inst,
                            read_insts.next_instruction(read_header).unwrap().unwrap()
                        );
                        assert_eq!(None, read_insts.next_instruction(read_header).unwrap());
                    }
                }
            }
        }
    }

    #[test]
    fn test_line_set_address() {
        let dir1 = &b"dir1"[..];
        let file1 = &b"file1"[..];

        let encoding = Encoding {
            format: Format::Dwarf32,
            version: 4,
            address_size: 8,
        };
        let line_encoding = LineEncoding {
            maximum_operations_per_instruction: 4,
            ..LineEncoding::default()
        };
        let mut program = LineProgram::new(
            encoding,
            line_encoding,
            LineString::String(dir1.to_vec()),
            None,
            LineString::String(file1.to_vec()),
            None,
        );

        program.begin_sequence(Some(Address::Constant(0x1000)));
        program.row().address_offset = 0x10;
        program.row().op_index = 2;
        program.generate_row();

        program.row().address_offset = 0x20;
        program.row().op_index = 3;
        // Subsequest offsets are relative to this address.
        program.set_address(Address::Constant(0x2000));
        program.row().address_offset = 0x30;
        program.row().op_index = 1;
        program.generate_row();
        program.end_sequence(0x40);

        let mut unit = Unit::new(encoding, program);
        let root = unit.get_mut(unit.root());
        root.set(constants::DW_AT_stmt_list, AttributeValue::LineProgramRef);
        let mut dwarf = Dwarf::new();
        dwarf.units.add(unit);
        let mut sections = Sections::new(EndianVec::new(LittleEndian));
        dwarf.write(&mut sections).unwrap();

        let read_dwarf = sections.read(LittleEndian);
        let read_unit_header = read_dwarf.units().next().unwrap().unwrap();
        let read_unit = read_dwarf.unit(read_unit_header).unwrap();
        let read_program = read_unit.line_program.unwrap();
        let mut rows = read_program.rows();

        let row = rows.next_row().unwrap().unwrap().1;
        assert_eq!(row.address(), 0x1010);
        assert_eq!(row.op_index(), 2);
        assert!(!row.end_sequence());

        let row = rows.next_row().unwrap().unwrap().1;
        assert_eq!(row.address(), 0x2030);
        assert_eq!(row.op_index(), 1);
        assert!(!row.end_sequence());

        let row = rows.next_row().unwrap().unwrap().1;
        assert_eq!(row.address(), 0x2040);
        assert_eq!(row.op_index(), 0);
        assert!(row.end_sequence());

        assert!(rows.next_row().unwrap().is_none());
    }

    // Test that the address/line advance is correct. We don't test for optimality.
    #[test]
    fn test_advance() {
        let encoding = Encoding {
            format: Format::Dwarf32,
            version: 4,
            address_size: 8,
        };

        let dir1 = &b"dir1"[..];
        let file1 = &b"file1"[..];

        for minimum_instruction_length in [1, 4] {
            for maximum_operations_per_instruction in [1, 3] {
                for line_base in [-5, 0] {
                    for line_range in [10, 20] {
                        let line_encoding = LineEncoding {
                            minimum_instruction_length,
                            maximum_operations_per_instruction,
                            line_base,
                            line_range,
                            default_is_stmt: true,
                        };
                        let mut program = LineProgram::new(
                            encoding,
                            line_encoding,
                            LineString::String(dir1.to_vec()),
                            None,
                            LineString::String(file1.to_vec()),
                            None,
                        );

                        let addresses = 0..50 * u64::from(minimum_instruction_length);
                        let lines = -10..25i64;
                        for address_advance in addresses.clone() {
                            program.set_address(Address::Constant(0x1000));
                            program.row().line = 0x10000;
                            program.generate_row();
                            for line_advance in lines.clone() {
                                {
                                    let row = program.row();
                                    row.address_offset += address_advance;
                                    row.line = row.line.wrapping_add(line_advance as u64);
                                }
                                program.generate_row();
                            }
                            let address_offset = program.row().address_offset
                                + u64::from(minimum_instruction_length);
                            program.end_sequence(address_offset);
                        }

                        let mut unit = Unit::new(encoding, program);
                        let root = unit.get_mut(unit.root());
                        root.set(constants::DW_AT_stmt_list, AttributeValue::LineProgramRef);

                        let mut dwarf = Dwarf::new();
                        dwarf.units.add(unit);
                        let mut sections = Sections::new(EndianVec::new(LittleEndian));
                        dwarf.write(&mut sections).unwrap();

                        let read_dwarf = sections.read(LittleEndian);
                        let read_unit_header = read_dwarf.units().next().unwrap().unwrap();
                        let read_unit = read_dwarf.unit(read_unit_header).unwrap();
                        let read_unit = read_unit.unit_ref(&read_dwarf);
                        let read_program = read_unit.line_program.clone().unwrap();

                        let mut rows = read_program.rows();
                        for address_advance in addresses.clone() {
                            let mut address;
                            let mut line;
                            {
                                let row = rows.next_row().unwrap().unwrap().1;
                                address = row.address();
                                line = row.line().unwrap().get();
                            }
                            assert_eq!(address, 0x1000);
                            assert_eq!(line, 0x10000);
                            for line_advance in lines.clone() {
                                let row = rows.next_row().unwrap().unwrap().1;
                                assert_eq!(row.address() - address, address_advance);
                                assert_eq!(
                                    (row.line().unwrap().get() as i64) - (line as i64),
                                    line_advance
                                );
                                address = row.address();
                                line = row.line().unwrap().get();
                            }
                            let row = rows.next_row().unwrap().unwrap().1;
                            assert!(row.end_sequence());
                        }
                    }
                }
            }
        }
    }

    #[test]
    fn test_line_string() {
        let version = 5;

        let file1 = "file1";

        for &address_size in &[4, 8] {
            for &format in &[Format::Dwarf32, Format::Dwarf64] {
                let encoding = Encoding {
                    format,
                    version,
                    address_size,
                };

                let files: &mut [&mut dyn Fn(&mut Dwarf) -> LineString] = &mut [
                    &mut |_dwarf| LineString::String(file1.as_bytes().to_vec()),
                    &mut |dwarf| LineString::StringRef(dwarf.strings.add(file1)),
                    &mut |dwarf| LineString::LineStringRef(dwarf.line_strings.add(file1)),
                ];

                for file in files {
                    let mut dwarf = Dwarf::new();
                    let file = file(&mut dwarf);

                    let mut program = LineProgram::new(
                        encoding,
                        LineEncoding::default(),
                        LineString::String(b"dir".to_vec()),
                        None,
                        file.clone(),
                        None,
                    );
                    program.set_address(Address::Constant(0x1000));
                    program.row().line = 0x10000;
                    program.generate_row();

                    let mut unit = Unit::new(encoding, program);
                    let root = unit.get_mut(unit.root());
                    root.set(constants::DW_AT_stmt_list, AttributeValue::LineProgramRef);
                    dwarf.units.add(unit);

                    let mut sections = Sections::new(EndianVec::new(LittleEndian));
                    dwarf.write(&mut sections).unwrap();

                    let read_dwarf = sections.read(LittleEndian);
                    let read_unit_header = read_dwarf.units().next().unwrap().unwrap();
                    let read_unit = read_dwarf.unit(read_unit_header).unwrap();
                    let read_unit = read_unit.unit_ref(&read_dwarf);
                    let read_program = read_unit.line_program.clone().unwrap();
                    let read_header = read_program.header();
                    let read_file = read_header.file(0).unwrap();
                    let read_path = read_unit.attr_string(read_file.path_name()).unwrap();
                    assert_eq!(read_path.slice(), file1.as_bytes());
                }
            }
        }
    }

    #[test]
    fn test_missing_comp_dir() {
        for &version in &[2, 3, 4, 5] {
            for &address_size in &[4, 8] {
                for &format in &[Format::Dwarf32, Format::Dwarf64] {
                    let encoding = Encoding {
                        format,
                        version,
                        address_size,
                    };
                    let mut program = LineProgram::new(
                        encoding,
                        LineEncoding::default(),
                        LineString::String(Vec::new()),
                        None,
                        LineString::String(Vec::new()),
                        None,
                    );
                    // Ensure the program is not empty.
                    let dir_id = program.default_directory();
                    let file_id =
                        program.add_file(LineString::String(b"file1".to_vec()), dir_id, None);
                    program.set_address(Address::Constant(0x1000));
                    program.row().file = file_id;
                    program.row().line = 0x10000;
                    program.generate_row();
                    program.end_sequence(20);

                    let mut unit = Unit::new(encoding, program);
                    let root = unit.get_mut(unit.root());
                    // Testing missing DW_AT_comp_dir/DW_AT_name.
                    root.set(constants::DW_AT_stmt_list, AttributeValue::LineProgramRef);

                    let mut dwarf = Dwarf::new();
                    dwarf.units.add(unit);
                    let mut sections = Sections::new(EndianVec::new(LittleEndian));
                    dwarf.write(&mut sections).unwrap();
                    let read_dwarf = sections.read(LittleEndian);
                    let _convert_dwarf =
                        Dwarf::from(&read_dwarf, &|address| Some(Address::Constant(address)))
                            .unwrap();
                }
            }
        }
    }

    #[test]
    fn test_separate_working_dir() {
        let working_dir = LineString::String(b"working".to_vec());
        let source_dir = LineString::String(b"source".to_vec());
        let source_file = LineString::String(b"file".to_vec());

        for &version in &[2, 3, 4, 5] {
            for &address_size in &[4, 8] {
                for &format in &[Format::Dwarf32, Format::Dwarf64] {
                    let encoding = Encoding {
                        format,
                        version,
                        address_size,
                    };
                    let mut program = LineProgram::new(
                        encoding,
                        LineEncoding::default(),
                        working_dir.clone(),
                        Some(source_dir.clone()),
                        source_file.clone(),
                        None,
                    );

                    assert_eq!(
                        &working_dir,
                        program.get_directory(program.default_directory())
                    );

                    // Ensure the program is not empty.
                    let dir_id = program.add_directory(source_dir.clone());
                    let file_id = program.add_file(source_file.clone(), dir_id, None);
                    program.begin_sequence(Some(Address::Constant(0x1000)));
                    program.row().file = file_id;
                    program.row().line = 0x10000;
                    program.generate_row();
                    program.end_sequence(20);

                    // Test LineProgram::from().
                    let mut unit = Unit::new(encoding, program);
                    let root = unit.get_mut(unit.root());
                    root.set(
                        constants::DW_AT_comp_dir,
                        AttributeValue::String(b"working".to_vec()),
                    );
                    root.set(
                        constants::DW_AT_name,
                        AttributeValue::String(b"source/file".to_vec()),
                    );
                    root.set(constants::DW_AT_stmt_list, AttributeValue::LineProgramRef);

                    let mut dwarf = Dwarf::new();
                    dwarf.units.add(unit);

                    let mut sections = Sections::new(EndianVec::new(LittleEndian));
                    dwarf.write(&mut sections).unwrap();
                    let read_dwarf = sections.read(LittleEndian);

                    let convert_dwarf =
                        Dwarf::from(&read_dwarf, &|address| Some(Address::Constant(address)))
                            .unwrap();
                    let convert_unit = convert_dwarf.units.iter().next().unwrap().1;
                    let convert_program = &convert_unit.line_program;

                    assert_eq!(
                        dwarf.get_line_string(&working_dir),
                        convert_dwarf.get_line_string(
                            convert_program.get_directory(convert_program.default_directory())
                        ),
                    );
                    let (_file_id, file, dir_id) = convert_program.files().next().unwrap();
                    let dir = convert_program.get_directory(dir_id);
                    assert_eq!(
                        dwarf.get_line_string(&source_file),
                        convert_dwarf.get_line_string(file)
                    );
                    assert_eq!(
                        dwarf.get_line_string(&source_dir),
                        convert_dwarf.get_line_string(dir),
                    );
                }
            }
        }
    }

    #[test]
    fn test_convert_header_string() {
        let convert = |dir_name: &[u8], file_name: &[u8]| {
            let encoding = Encoding {
                format: Format::Dwarf32,
                version: 5,
                address_size: 8,
            };
            let mut program = LineProgram::new(
                encoding,
                LineEncoding::default(),
                LineString::String(b"working".to_vec()),
                None,
                LineString::String(b"source".to_vec()),
                None,
            );
            let dir_id = program.add_directory(LineString::String(dir_name.to_vec()));
            let file_id = program.add_file(LineString::String(file_name.to_vec()), dir_id, None);
            program.begin_sequence(Some(Address::Constant(0x1000)));
            program.row().file = file_id;
            program.row().line = 1;
            program.generate_row();
            program.end_sequence(20);

            let mut unit = Unit::new(encoding, program);
            let root = unit.get_mut(unit.root());
            root.set(constants::DW_AT_stmt_list, AttributeValue::LineProgramRef);
            let mut dwarf = Dwarf::new();
            dwarf.units.add(unit);
            let mut sections = Sections::new(EndianVec::new(LittleEndian));
            dwarf.write(&mut sections).unwrap();

            let read_dwarf = sections.read(LittleEndian);
            let read_unit_header = read_dwarf.units().next().unwrap().unwrap();
            let read_unit = read_dwarf.unit(read_unit_header).unwrap();
            let read_program = read_unit.line_program.unwrap();

            // Converting to version 5 succeeds.
            let mut convert_line_strings = LineStringTable::default();
            let mut convert_strings = StringTable::default();
            ConvertLineProgram::new(
                &read_dwarf,
                read_program.clone(),
                None,
                None,
                None,
                &mut convert_line_strings,
                &mut convert_strings,
            )
            .unwrap();

            // Converting to version 4 fails.
            let mut convert_line_strings = LineStringTable::default();
            let mut convert_strings = StringTable::default();
            let result = ConvertLineProgram::new(
                &read_dwarf,
                read_program,
                None,
                Some(Encoding {
                    version: 4,
                    ..encoding
                }),
                None,
                &mut convert_line_strings,
                &mut convert_strings,
            );
            assert_eq!(
                result.err(),
                Some(crate::write::ConvertError::UnsupportedLineStringForm)
            );
        };
        convert(b"dir", b"");
        convert(b"", b"file");
    }

    #[test]
    fn test_file_source() {
        let version = 5;

        let source1 = "source1";

        for &address_size in &[4, 8] {
            for &format in &[Format::Dwarf32, Format::Dwarf64] {
                let encoding = Encoding {
                    format,
                    version,
                    address_size,
                };

                let sources: &mut [&mut dyn Fn(&mut Dwarf) -> LineString] = &mut [
                    &mut |_dwarf| LineString::String(source1.as_bytes().to_vec()),
                    &mut |dwarf| LineString::StringRef(dwarf.strings.add(source1)),
                    &mut |dwarf| LineString::LineStringRef(dwarf.line_strings.add(source1)),
                ];

                for source in sources {
                    let mut dwarf = Dwarf::new();
                    let source = Some(source(&mut dwarf));

                    let mut program = LineProgram::new(
                        encoding,
                        LineEncoding::default(),
                        LineString::String(b"dir".to_vec()),
                        None,
                        LineString::String(b"file".to_vec()),
                        Some(FileInfo {
                            timestamp: 0,
                            size: 0,
                            md5: [0; 16],
                            source,
                        }),
                    );
                    program.file_has_source = true;

                    let file_id = program.files().next().unwrap().0;
                    program.begin_sequence(Some(Address::Constant(0x1000)));
                    program.row().file = file_id;
                    program.row().line = 0x10000;
                    program.generate_row();
                    program.end_sequence(20);

                    let mut unit = Unit::new(encoding, program);
                    let root = unit.get_mut(unit.root());
                    root.set(constants::DW_AT_stmt_list, AttributeValue::LineProgramRef);
                    dwarf.units.add(unit);

                    let mut sections = Sections::new(EndianVec::new(LittleEndian));
                    dwarf.write(&mut sections).unwrap();

                    let read_dwarf = sections.read(LittleEndian);
                    let read_unit_header = read_dwarf.units().next().unwrap().unwrap();
                    let read_unit = read_dwarf.unit(read_unit_header).unwrap();
                    let read_unit = read_unit.unit_ref(&read_dwarf);
                    let read_program = read_unit.line_program.clone().unwrap();
                    let read_header = read_program.header();
                    let read_file = read_header.file(0).unwrap();
                    let read_source = read_unit.attr_string(read_file.source().unwrap()).unwrap();
                    assert_eq!(read_source.slice(), source1.as_bytes());

                    let convert_dwarf =
                        Dwarf::from(&read_dwarf, &|address| Some(Address::Constant(address)))
                            .unwrap();
                    let (_, convert_unit) = convert_dwarf.units.iter().next().unwrap();
                    let convert_program = &convert_unit.line_program;
                    let convert_file_id = convert_program.files().next().unwrap().0;
                    let convert_file_info = convert_program.get_file_info(convert_file_id);
                    assert_eq!(
                        convert_dwarf.get_line_string(convert_file_info.source.as_ref().unwrap()),
                        source1.as_bytes(),
                    );
                }
            }
        }
    }
}
