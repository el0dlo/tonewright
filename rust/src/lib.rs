//! The parts of Tonewright Studio that move whole media files: exporting songs and opening audio files.
//! The C++ side is `src/media.cpp`; the declarations there must match the functions below.
mod export;
mod import;

use std::{ffi::c_void, slice};

#[repr(C)]
pub struct ExportJob {
    ctx: *mut c_void,
    /// Renders the next `n` frames of one track. Different tracks are rendered on different threads.
    render: extern "C" fn(*mut c_void, u32, *mut f32, *mut f32, u32),
    /// Applies the master volume and limiter in place.
    master: extern "C" fn(*mut c_void, *mut f32, *mut f32, u32),
    /// Writes interleaved stereo frames to the file; returns false when that fails.
    encode: extern "C" fn(*mut c_void, *const f32, u64) -> bool,
}

struct Shared<'a>(&'a ExportJob);
// SAFETY: the C++ side promises that its callbacks may run on other threads.
unsafe impl Sync for Shared<'_> {}
impl Shared<'_> {
    fn render(&self, track: usize, l: &mut [f32], r: &mut [f32]) {
        (self.0.render)(self.0.ctx, track as u32, l.as_mut_ptr(), r.as_mut_ptr(), l.len() as u32)
    }
    fn master(&self, l: &mut [f32], r: &mut [f32]) {
        (self.0.master)(self.0.ctx, l.as_mut_ptr(), r.as_mut_ptr(), l.len() as u32)
    }
    fn encode(&self, x: &[f32]) -> bool {
        (self.0.encode)(self.0.ctx, x.as_ptr(), x.len() as u64 / 2)
    }
}

/// Renders, mixes and writes a song. Returns false if the file could not be written.
///
/// # Safety
/// The callbacks must accept being called from other threads as described on `ExportJob`.
#[no_mangle]
pub unsafe extern "C" fn tw_export(job: *const ExportJob, tracks: u32, frames: u64, tail: u64) -> bool {
    let job = Shared(unsafe { &*job });
    export::run(
        tracks as usize,
        frames as usize,
        tail as usize,
        &|t, l, r| job.render(t, l, r),
        &mut |l, r| job.master(l, r),
        &|x| job.encode(x),
    )
}

/// Splits decoded audio into `n` left and right samples at the engine's rate; `ratio` is file rate / engine rate.
///
/// # Safety
/// `raw` holds `frames * channels` samples (`channels` > 0); `l` and `r` have room for `n`.
#[no_mangle]
pub unsafe extern "C" fn tw_convert(raw: *const f32, frames: usize, channels: usize, ratio: f64, l: *mut f32, r: *mut f32, n: usize) {
    let (raw, l, r) = unsafe { (slice::from_raw_parts(raw, frames * channels), slice::from_raw_parts_mut(l, n), slice::from_raw_parts_mut(r, n)) };
    import::convert(raw, channels, ratio, l, r);
}

/// Lowest and highest value of every `bucket` frames, for drawing the waveform.
///
/// # Safety
/// `l` and `r` hold `n` samples; `lo` and `hi` have room for `n / bucket` rounded up.
#[no_mangle]
pub unsafe extern "C" fn tw_peaks(l: *const f32, r: *const f32, n: usize, bucket: usize, lo: *mut f32, hi: *mut f32) {
    let m = n.div_ceil(bucket);
    let (l, r, lo, hi) = unsafe {
        (slice::from_raw_parts(l, n), slice::from_raw_parts(r, n), slice::from_raw_parts_mut(lo, m), slice::from_raw_parts_mut(hi, m))
    };
    import::peaks(l, r, bucket, lo, hi);
}
