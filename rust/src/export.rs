//! Song export: tracks render side by side, are mixed in order, and are encoded while the next part renders.
use std::sync::atomic::{AtomicUsize, Ordering::Relaxed};
use std::sync::{mpsc, Mutex};
use std::thread;

/// Frames per part: a multiple of the engine's 64-frame block, so the result does not depend on it.
const PART: usize = 64 * 1500;
/// Quieter than this counts as silence at the end of the song.
const SILENCE: f32 = 1e-4;

pub fn run(
    tracks: usize,
    frames: usize,
    tail: usize,
    render: &(dyn Fn(usize, &mut [f32], &mut [f32]) + Sync),
    master: &mut dyn FnMut(&mut [f32], &mut [f32]),
    encode: &(dyn Fn(&[f32]) -> bool + Sync),
) -> bool {
    let threads = thread::available_parallelism().map_or(1, |n| n.get()).min(tracks).max(1);
    let stems: Vec<_> = (0..tracks).map(|_| Mutex::new((vec![0f32; PART], vec![0f32; PART]))).collect();
    let (send, parts) = mpsc::sync_channel::<Vec<f32>>(2);
    thread::scope(|s| {
        let writer = s.spawn(move || parts.into_iter().all(|p| encode(&p)));
        let mut end = Trim { held: Vec::new(), heard: false };
        let (mut l, mut r) = (vec![0f32; PART], vec![0f32; PART]);
        let mut done = 0;
        while done < frames {
            let n = PART.min(frames - done);
            let next = AtomicUsize::new(0);
            let work = || loop {
                let t = next.fetch_add(1, Relaxed);
                let Some(stem) = stems.get(t) else { break };
                let (l, r) = &mut *stem.lock().unwrap();
                render(t, &mut l[..n], &mut r[..n]);
            };
            thread::scope(|s| {
                for _ in 1..threads { s.spawn(work); }
                work();
            });
            let (l, r) = (&mut l[..n], &mut r[..n]);
            l.fill(0.0);
            r.fill(0.0);
            for stem in &stems {
                let stem = stem.lock().unwrap();
                for (a, b) in l.iter_mut().zip(&stem.0) { *a += b; }
                for (a, b) in r.iter_mut().zip(&stem.1) { *a += b; }
            }
            master(l, r);
            let ready = end.push(l, r);
            if !ready.is_empty() && send.send(ready).is_err() { break; } // the writer gave up
            done += n;
        }
        let _ = send.send(end.finish(tail));
        drop(send);
        writer.join().unwrap()
    })
}

/// Holds quiet audio back until something audible follows, so the song does not end in long silence.
struct Trim { held: Vec<f32>, heard: bool }
impl Trim {
    fn push(&mut self, l: &[f32], r: &[f32]) -> Vec<f32> {
        let before = self.held.len();
        self.held.extend(l.iter().zip(r).flat_map(|(l, r)| [*l, *r]));
        match l.iter().zip(r).rposition(|(l, r)| l.abs() >= SILENCE || r.abs() >= SILENCE) {
            Some(i) => {
                self.heard = true;
                let rest = self.held.split_off(before + (i + 1) * 2);
                std::mem::replace(&mut self.held, rest)
            }
            None => Vec::new(),
        }
    }
    fn finish(mut self, tail: usize) -> Vec<f32> {
        self.held.truncate((tail + !self.heard as usize) * 2);
        self.held
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn song(tracks: usize, frames: usize, sound: impl Fn(usize, usize) -> f32 + Sync) -> Vec<f32> {
        let pos: Vec<_> = (0..tracks).map(|_| AtomicUsize::new(0)).collect();
        let out = Mutex::new(Vec::new());
        assert!(run(tracks, frames, 100, &|t, l, r| {
            let p = pos[t].fetch_add(l.len(), Relaxed);
            for i in 0..l.len() { l[i] = sound(t, p + i); r[i] = -l[i]; }
        }, &mut |l, _| for v in l { *v *= 0.5 }, &|x| { out.lock().unwrap().extend_from_slice(x); true }));
        out.into_inner().unwrap()
    }

    #[test]
    fn mixes_every_track_in_order() {
        let frames = PART * 2 + 777;
        let out = song(5, frames, |t, i| (t + 1) as f32 * 0.01 + (i % 100) as f32 * 0.001);
        assert_eq!(out.len(), frames * 2);
        for i in (0..frames).step_by(501) {
            let mut sum = 0.0;
            for t in 0..5 { sum += (t + 1) as f32 * 0.01 + (i % 100) as f32 * 0.001; }
            assert_eq!((out[i * 2], out[i * 2 + 1]), (sum * 0.5, -sum));
        }
    }
    #[test]
    fn trims_only_the_end() {
        // sound, a long gap that must stay, one last sample, then silence
        let last = PART * 3 + 5;
        let out = song(1, PART * 5, |_, i| if i < 10 || i == last { 0.5 } else { 0.0 });
        assert_eq!(out.len(), (last + 1 + 100) * 2);
        assert_eq!(out[last * 2 + 1], -0.5);
        assert_eq!(song(2, PART, |_, _| 0.0).len(), 101 * 2);
        assert_eq!(song(0, 50, |_, _| 0.0).len(), 50 * 2);
    }
    #[test]
    fn reports_a_failed_write() {
        let quiet = &mut |_: &mut [f32], _: &mut [f32]| {};
        assert!(!run(1, PART * 20, 0, &|_, l, _| l.fill(1.0), quiet, &|_| false));
    }
}
