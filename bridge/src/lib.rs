//! Private synchronous ABI. Caller buffers live only for the current call.
use shiftloom_engines::Res;
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::sync::atomic::{AtomicBool, Ordering};

static ACTIVE: AtomicBool = AtomicBool::new(false);
struct Permit;
impl Permit {
    fn take() -> Res<Self> {
        ACTIVE
            .compare_exchange(false, true, Ordering::AcqRel, Ordering::Acquire)
            .map(|_| Self)
            .map_err(|_| "another engine job is running".into())
    }
}
impl Drop for Permit {
    fn drop(&mut self) {
        ACTIVE.store(false, Ordering::Release);
    }
}

fn boundary(error: *mut u8, capacity: u64, call: impl FnOnce() -> Res<()>) -> u8 {
    if error.is_null() || !(2..=65536).contains(&capacity) {
        return 1;
    }
    unsafe {
        *error = 0;
    }
    let result = catch_unwind(AssertUnwindSafe(call));
    let message = match &result {
        Ok(Ok(())) => return 0,
        Ok(Err(message)) => message.as_str(),
        Err(_) => "shared engine stopped unexpectedly",
    };
    let mut n = message.len().min(capacity as usize - 1);
    while !message.is_char_boundary(n) {
        n -= 1;
    }
    unsafe {
        std::ptr::copy_nonoverlapping(message.as_ptr(), error, n);
        *error.add(n) = 0;
    }
    1
}

unsafe fn borrowed<'a, T>(p: *const T, n: usize) -> Res<&'a [T]> {
    if n == 0 {
        return Ok(&[]);
    }
    if p.is_null()
        || !p.is_aligned()
        || n > isize::MAX as usize / size_of::<T>()
        || (p as usize).checked_add(n * size_of::<T>()).is_none()
    {
        return Err("invalid engine buffer".into());
    }
    Ok(unsafe { std::slice::from_raw_parts(p, n) })
}
mod align;
mod repair;
