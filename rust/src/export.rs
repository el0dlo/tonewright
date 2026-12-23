//! Song export: groups of tracks render side by side, are then mixed, and are encoded while the next part renders.
use std::sync::atomic::{AtomicUsize, Ordering::Relaxed};
use std::sync::mpsc;
use std::thread;

/// Frames per part: a multiple of the engine's 64-frame block, so the result does not depend on it.
pub const PART: usize = 64 * 1500;
/// Quieter than this counts as silence at the end of the song.
const SILENCE: f32 = 1e-4;

pub fn run(
    groups: usize,
    frames: usize,
    tail: usize,
    render: &(dyn Fn(usize, usize) + Sync),
    master: &mut dyn FnMut(&mut [f32], &mut [f32]),
    encode: &(dyn Fn(&[f32]) -> bool + Sync),
) -> bool {
    let threads = thread::available_parallelism().map_or(1, |n| n.get()).min(groups).max(1);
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
                let g = next.fetch_add(1, Relaxed);
                if g >= groups { break }
                render(g, n);
            };
            thread::scope(|s| {
                for _ in 1..threads { s.spawn(work); }
                work();
            });
            let (l, r) = (&mut l[..n], &mut r[..n]);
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
    use std::sync::Mutex;

    /// Exports a song whose tracks are described by `sound(track, frame)`; the right side is the left one inverted.
    fn song(tracks: usize, frames: usize, sound: impl Fn(usize, usize) -> f32 + Sync) -> Vec<f32> {
        let bufs: Vec<_> = (0..tracks).map(|_| Mutex::new((0usize, Vec::new()))).collect();
        let out = Mutex::new(Vec::new());
        assert!(run(tracks, frames, 100, &|t, n| {
            let (pos, buf) = &mut *bufs[t].lock().unwrap();
            *buf = (0..n).map(|i| sound(t, *pos + i)).collect();
            *pos += n;
        }, &mut |l, r| {
            for i in 0..l.len() {
                let sum: f32 = bufs.iter().map(|b| b.lock().unwrap().1[i]).fold(0.0, |a, b| a + b);
                (l[i], r[i]) = (sum * 0.5, -sum);
            }
        }, &|x| { out.lock().unwrap().extend_from_slice(x); true }));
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
        assert!(!run(1, PART * 20, 0, &|_, _| {}, &mut |l, _| l.fill(1.0), &|_| false));
    }
}
