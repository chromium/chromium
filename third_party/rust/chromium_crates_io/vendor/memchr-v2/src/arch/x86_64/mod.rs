/*!
Vector algorithms for the `x86_64` target.
*/

// Targets without SSE2 (such as x86_64-unknown-none) cannot compile these
// modules' #[target_feature] functions, even though the dispatcher below
// correctly falls back to the architecture-independent implementation.
#[cfg(target_feature = "sse2")]
pub mod avx2;
#[cfg(target_feature = "sse2")]
pub mod sse2;

pub(crate) mod memchr;
