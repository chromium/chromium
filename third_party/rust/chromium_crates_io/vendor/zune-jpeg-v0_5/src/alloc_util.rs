/*
 * Copyright (c) 2026.
 *
 * This software is free software;
 *
 * You can redistribute it or modify it under terms of the MIT, Apache License or Zlib license
 */

//! Fallible `Vec` allocation helpers for `no_std + alloc`.

use alloc::vec::Vec;
use core::alloc::Layout;

use crate::errors::DecodeErrors;

#[inline]
pub(crate) fn check_array_layout<T>(len: usize, err: &'static str) -> Result<(), DecodeErrors> {
    Layout::array::<T>(len)
        .map(|_| ())
        .map_err(|_| DecodeErrors::FormatStatic(err))
}

pub(crate) fn try_vec_with_capacity<T>(
    cap: usize, err: &'static str
) -> Result<Vec<T>, DecodeErrors> {
    check_array_layout::<T>(cap, err)?;
    let mut buf = Vec::new();
    buf.try_reserve_exact(cap)
        .map_err(|_| DecodeErrors::FormatStatic(err))?;
    Ok(buf)
}

pub(crate) fn try_vec_filled<T: Copy>(
    len: usize, value: T, err: &'static str
) -> Result<Vec<T>, DecodeErrors> {
    let mut buf = try_vec_with_capacity(len, err)?;
    buf.resize(len, value);
    Ok(buf)
}

pub(crate) fn try_resize_preserving<T: Copy>(
    buf: &mut Vec<T>, len: usize, value: T, err: &'static str
) -> Result<(), DecodeErrors> {
    check_array_layout::<T>(len, err)?;
    // Reserve before clearing so allocation failure preserves existing contents.
    buf.try_reserve_exact(len.saturating_sub(buf.len()))
        .map_err(|_| DecodeErrors::FormatStatic(err))?;
    buf.clear();
    buf.resize(len, value);
    Ok(())
}

pub(crate) fn try_vec_from_slice<T: Copy>(
    slice: &[T], err: &'static str
) -> Result<Vec<T>, DecodeErrors> {
    let mut buf = try_vec_with_capacity(slice.len(), err)?;
    buf.extend_from_slice(slice);
    Ok(buf)
}

pub(crate) fn try_extend_from_slice<T: Copy>(
    buf: &mut Vec<T>, slice: &[T], err: &'static str
) -> Result<(), DecodeErrors> {
    let new_len = buf
        .len()
        .checked_add(slice.len())
        .ok_or(DecodeErrors::FormatStatic(err))?;
    check_array_layout::<T>(new_len, err)?;
    buf.try_reserve_exact(slice.len())
        .map_err(|_| DecodeErrors::FormatStatic(err))?;
    buf.extend_from_slice(slice);
    Ok(())
}

pub(crate) fn try_push<T>(
    buf: &mut Vec<T>, value: T, err: &'static str
) -> Result<(), DecodeErrors> {
    if buf.len() == buf.capacity() {
        let new_len = buf
            .len()
            .checked_add(1)
            .ok_or(DecodeErrors::FormatStatic(err))?;
        check_array_layout::<T>(new_len, err)?;
        buf.try_reserve(1)
            .or_else(|_| buf.try_reserve_exact(1))
            .map_err(|_| DecodeErrors::FormatStatic(err))?;
    }
    buf.push(value);
    Ok(())
}

#[cfg(test)]
mod tests {
    use alloc::vec;
    use core::mem::size_of;

    use super::{
        try_extend_from_slice, try_push, try_resize_preserving, try_vec_filled,
        try_vec_from_slice, try_vec_with_capacity
    };

    #[test]
    fn try_vec_filled_rejects_overflow_and_isize_limit() {
        assert_eq!(try_vec_filled(0, 7_i16, "oom").unwrap(), []);
        assert_eq!(try_vec_filled(4, 128_i16, "oom").unwrap(), [128; 4]);
        assert!(try_vec_filled::<i16>(usize::MAX, 0, "oom").is_err());

        let too_many_i16 = (isize::MAX as usize) / size_of::<i16>() + 1;
        assert!(try_vec_filled::<i16>(too_many_i16, 0, "oom").is_err());
        assert!(try_vec_with_capacity::<i16>(too_many_i16, "oom").is_err());
    }

    #[test]
    fn try_resize_preserving_keeps_previous_contents_on_failure() {
        let mut buf = vec![42_i16; 8];
        let cap = buf.capacity();
        let too_many = (isize::MAX as usize) / size_of::<i16>() + 1;

        assert!(try_resize_preserving(&mut buf, too_many, 0, "oom").is_err());
        assert_eq!(buf, [42; 8]);
        assert_eq!(buf.capacity(), cap);

        try_resize_preserving(&mut buf, 4, 9, "oom").unwrap();
        assert_eq!(buf, [9; 4]);
        assert_eq!(buf.capacity(), cap);

        try_resize_preserving(&mut buf, 12, 3, "oom").unwrap();
        assert_eq!(buf, [3; 12]);
        assert!(buf.capacity() >= 12);
    }

    #[test]
    fn slice_and_push_helpers_copy_and_append() {
        let mut buf = try_vec_from_slice(&[1_u8, 2, 3], "oom").unwrap();
        assert_eq!(buf, [1, 2, 3]);

        try_extend_from_slice(&mut buf, &[4, 5], "oom").unwrap();
        assert_eq!(buf, [1, 2, 3, 4, 5]);

        try_push(&mut buf, 6, "oom").unwrap();
        assert_eq!(buf, [1, 2, 3, 4, 5, 6]);
    }
}
