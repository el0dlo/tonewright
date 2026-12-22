//! Turning a decoded audio file into the engine's format on several CPU cores.
use std::thread;

/// Left and right channel at the engine's rate, with cubic interpolation when the rates differ.
pub fn convert(raw: &[f32], ch: usize, ratio: f64, l: &mut [f32], r: &mut [f32]) {
    let cores = if l.len() < 1 << 17 { 1 } else { thread::available_parallelism().map_or(1, |n| n.get()).min(8) };
    let step = l.len() / cores + 1;
    thread::scope(|s| {
        for (k, (l, r)) in l.chunks_mut(step).zip(r.chunks_mut(step)).enumerate() {
            let mut job = move || part(raw, ch, ratio, k * step, l, r);
            if cores == 1 { job() } else { s.spawn(job); }
        }
    });
}

fn part(raw: &[f32], ch: usize, ratio: f64, first: usize, l: &mut [f32], r: &mut [f32]) {
    let (frames, right) = (raw.len() / ch, usize::from(ch > 1));
    if ratio == 1.0 {
        for ((f, l), r) in raw[first * ch..].chunks_exact(ch).zip(l).zip(r) { *l = f[0]; *r = f[right]; }
        return;
    }
    for (k, (l, r)) in l.iter_mut().zip(r).enumerate() {
        let x = (first + k) as f64 * ratio;
        let i = x as usize;
        let t = (x - i as f64) as f32;
        let cubic = |c: usize| {
            let [a, b, c, d]: [f32; 4] = if i >= 1 && i + 2 < frames {
                let w = &raw[(i - 1) * ch..(i + 3) * ch];
                [w[c], w[ch + c], w[2 * ch + c], w[3 * ch + c]]
            } else {
                // silence before the first and after the last sample
                std::array::from_fn(|q| if i + q >= 1 && i + q - 1 < frames { raw[(i + q - 1) * ch + c] } else { 0.0 })
            };
            b + 0.5 * t * (c - a + t * (2.0 * a - 5.0 * b + 4.0 * c - d + t * (3.0 * (b - c) + d - a)))
        };
        *l = cubic(0);
        *r = if right == 0 { *l } else { cubic(right) };
    }
}

pub fn peaks(l: &[f32], r: &[f32], bucket: usize, lo: &mut [f32], hi: &mut [f32]) {
    for (((l, r), lo), hi) in l.chunks(bucket).zip(r.chunks(bucket)).zip(lo).zip(hi) {
        // eight running extremes at once, which the compiler turns into vector instructions
        let (mut mn, mut mx) = ([0f32; 8], [0f32; 8]);
        for (l, r) in l.chunks(8).zip(r.chunks(8)) {
            for (((l, r), mn), mx) in l.iter().zip(r).zip(&mut mn).zip(&mut mx) {
                let s = (l + r) * 0.5;
                *mn = if s < *mn { s } else { *mn };
                *mx = if s > *mx { s } else { *mx };
            }
        }
        *lo = mn.into_iter().fold(0.0, f32::min);
        *hi = mx.into_iter().fold(0.0, f32::max);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn keeps_channels_apart_at_the_same_rate() {
        let raw: Vec<f32> = (0..900_000).map(|i| i as f32).collect();
        for ch in 1..=3 {
            let n = raw.len() / ch;
            let (mut l, mut r) = (vec![0.0; n], vec![0.0; n]);
            convert(&raw, ch, 1.0, &mut l, &mut r);
            assert!((0..n).all(|i| l[i] == raw[i * ch] && r[i] == raw[i * ch + (ch > 1) as usize]));
        }
    }
    #[test]
    fn resampling_follows_the_waveform_and_survives_tiny_files() {
        let raw: Vec<f32> = (0..300_000).flat_map(|i| [(i as f32 * 0.02).sin(), (i as f32 * 0.02).cos()]).collect();
        let ratio = 44100.0 / 48000.0;
        let (mut l, mut r) = (vec![0.0; 326_000], vec![0.0; 326_000]);
        convert(&raw, 2, ratio, &mut l, &mut r);
        for i in (10..326_000).step_by(37) {
            let x = i as f64 * ratio * 0.02;
            assert!((l[i] - x.sin() as f32).abs() < 0.01 && (r[i] - x.cos() as f32).abs() < 0.01, "{i}");
        }
        convert(&[], 2, 0.5, &mut [], &mut []);
        convert(&[0.5], 1, 0.5, &mut [0.0; 2], &mut [0.0; 2]);
    }
    #[test]
    fn peaks_cover_every_sample() {
        let mut l = vec![0.0; 1000];
        (l[255], l[256], l[999]) = (0.8, -0.6, 0.4);
        let (mut lo, mut hi) = ([9.0; 4], [9.0; 4]);
        peaks(&l, &l, 256, &mut lo, &mut hi);
        assert_eq!((lo, hi), ([0.0, -0.6, 0.0, 0.0], [0.8, 0.0, 0.0, 0.4]));
    }
}
