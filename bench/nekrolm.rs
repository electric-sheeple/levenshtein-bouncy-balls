// The C interface of the unsafe Rust implementation of Nekrolm. The crate `unchecked` is the gist file.
use std::slice;

/// The C++ driver keeps both strings alive and supplies non-null pointers even for empty strings.
#[no_mangle]
pub unsafe extern "C" fn nekrolm_pair(a: *const u8, m: usize, b: *const u8, n: usize) -> u64 {
    let left = unsafe { slice::from_raw_parts(a, m) };
    let right = unsafe { slice::from_raw_parts(b, n) };
    unchecked::levenshtein(left, right)
}
