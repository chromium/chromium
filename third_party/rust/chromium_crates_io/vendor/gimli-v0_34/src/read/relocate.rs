#[cfg(feature = "read")]
use alloc::borrow::Cow;
use core::fmt;

use crate::common::Format;
use crate::read::{Reader, ReaderOffset, ReaderOffsetId, Result};

/// Trait for relocating addresses and offsets while reading a section.
pub trait Relocate<T: ReaderOffset = usize> {
    /// Relocate an address which was read from the given section offset.
    fn relocate_address(&self, offset: T, value: u64) -> Result<u64>;

    /// Relocate a value which was read from the given section offset.
    fn relocate_offset(&self, offset: T, value: T) -> Result<T>;
}

/// A `Reader` which applies relocations to addresses and offsets.
///
/// This is useful for reading sections which contain relocations,
/// such as those in a relocatable object file.
/// It is generally not used for reading sections in an executable file.
#[derive(Clone)]
pub struct RelocateReader<R: Reader, T: Relocate<R::Offset>> {
    end_offset: R::Offset,
    reader: R,
    relocate: T,
}

impl<R, T> RelocateReader<R, T>
where
    R: Reader,
    T: Relocate<R::Offset>,
{
    /// Create a new `RelocateReader` which applies relocations to the given section reader.
    pub fn new(reader: R, relocate: T) -> Self {
        let end_offset = reader.len();
        Self {
            end_offset,
            reader,
            relocate,
        }
    }

    /// Get a reference to the underlying section reader.
    pub fn inner(&self) -> &R {
        &self.reader
    }
}

impl<R, T> fmt::Debug for RelocateReader<R, T>
where
    R: Reader,
    T: Relocate<R::Offset>,
{
    fn fmt(&self, fmt: &mut fmt::Formatter<'_>) -> core::result::Result<(), fmt::Error> {
        fmt.debug_tuple("RelocateReader")
            .field(&self.reader)
            .finish()
    }
}

impl<R, T> Reader for RelocateReader<R, T>
where
    R: Reader,
    T: Relocate<R::Offset> + fmt::Debug + Clone,
{
    type Endian = R::Endian;
    type Offset = R::Offset;

    fn read_address(&mut self, address_size: u8) -> Result<u64> {
        let offset = self.end_offset - self.reader.len();
        let value = self.reader.read_address(address_size)?;
        self.relocate.relocate_address(offset, value)
    }

    fn read_offset(&mut self, format: Format) -> Result<R::Offset> {
        let offset = self.end_offset - self.reader.len();
        let value = self.reader.read_offset(format)?;
        self.relocate.relocate_offset(offset, value)
    }

    fn read_sized_offset(&mut self, size: u8) -> Result<R::Offset> {
        let offset = self.end_offset - self.reader.len();
        let value = self.reader.read_sized_offset(size)?;
        self.relocate.relocate_offset(offset, value)
    }

    #[inline]
    fn truncate(&mut self, len: Self::Offset) -> Result<()> {
        let offset = self.end_offset - self.reader.len();
        self.reader.truncate(len)?;
        self.end_offset = offset + self.reader.len();
        Ok(())
    }

    #[inline]
    fn split(&mut self, len: Self::Offset) -> Result<Self> {
        let mut other = self.clone();
        other.truncate(len)?;
        self.reader.skip(len)?;
        Ok(other)
    }

    // Methods that do not need to update `end_offset` can delegate to `self.reader`.

    #[inline]
    fn endian(&self) -> Self::Endian {
        self.reader.endian()
    }

    #[inline]
    fn len(&self) -> Self::Offset {
        self.reader.len()
    }

    #[inline]
    fn empty(&mut self) {
        self.reader.empty()
    }

    #[inline]
    fn offset_from(&self, base: &Self) -> Self::Offset {
        self.reader.offset_from(&base.reader)
    }

    #[inline]
    fn offset_id(&self) -> ReaderOffsetId {
        self.reader.offset_id()
    }

    #[inline]
    fn lookup_offset_id(&self, id: ReaderOffsetId) -> Option<Self::Offset> {
        self.reader.lookup_offset_id(id)
    }

    #[inline]
    fn find(&self, byte: u8) -> Result<Self::Offset> {
        self.reader.find(byte)
    }

    #[inline]
    fn skip(&mut self, len: Self::Offset) -> Result<()> {
        self.reader.skip(len)
    }

    #[cfg(not(feature = "read"))]
    fn cannot_implement() -> super::reader::seal_if_no_alloc::Sealed {
        super::reader::seal_if_no_alloc::Sealed
    }

    #[cfg(feature = "read")]
    #[inline]
    fn to_slice(&self) -> Result<Cow<'_, [u8]>> {
        self.reader.to_slice()
    }

    #[cfg(feature = "read")]
    #[inline]
    fn to_string(&self) -> Result<Cow<'_, str>> {
        self.reader.to_string()
    }

    #[cfg(feature = "read")]
    #[inline]
    fn to_string_lossy(&self) -> Result<Cow<'_, str>> {
        self.reader.to_string_lossy()
    }

    #[inline]
    fn read_slice(&mut self, buf: &mut [u8]) -> Result<()> {
        self.reader.read_slice(buf)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{EndianSlice, LittleEndian};

    // Returns the offset only, ignores the value.
    #[derive(Debug, Clone, Copy)]
    struct ReadOffset;

    impl Relocate for ReadOffset {
        fn relocate_address(&self, offset: usize, _value: u64) -> Result<u64> {
            Ok(offset as u64)
        }

        fn relocate_offset(&self, offset: usize, _value: usize) -> Result<usize> {
            Ok(offset)
        }
    }

    #[test]
    fn test_relocate_offsets() {
        let format = Format::Dwarf32;
        let buf = [0; 32];
        let section = EndianSlice::new(&buf, LittleEndian);
        let mut reader = RelocateReader::new(section, ReadOffset);

        assert_eq!(reader.read_address(4), Ok(0));
        assert_eq!(reader.read_offset(format), Ok(4));
        reader.skip(1).unwrap();
        assert_eq!(reader.read_sized_offset(2), Ok(9));

        // Split offset is still from start of original section.
        let mut first = reader.split(8).unwrap();
        assert_eq!(first.read_address(4), Ok(11));
        assert_eq!(reader.read_address(4), Ok(19));

        // Split of a split.
        let mut second = first.split(2).unwrap();
        assert_eq!(second.read_sized_offset(2), Ok(15));
        assert_eq!(first.read_sized_offset(2), Ok(17));

        // Truncate does not change offset.
        reader.truncate(8).unwrap();
        assert_eq!(reader.read_offset(format), Ok(23));
        assert_eq!(reader.read_offset(format), Ok(27));
        assert!(reader.is_empty());

        // A failed truncate leaves the reader unchanged.
        let mut reader = RelocateReader::new(section, ReadOffset);
        reader.skip(4).unwrap();
        assert!(reader.truncate(100).is_err());
        assert_eq!(reader.read_address(4), Ok(4));
    }
}
