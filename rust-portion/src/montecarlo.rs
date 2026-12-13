use std::io;
use std::sync::{
    Arc, Barrier, Mutex, OnceLock,
    atomic::{AtomicBool, Ordering},
};
use std::thread::{self, JoinHandle};

struct Pcg32 {
    state: u64,
    increment: u64,
}

impl Pcg32 {
    fn for_worker(worker_id: usize) -> Self {
        let worker_id = worker_id as u64;
        let mut rng = Self {
            state: 0,
            increment: ((worker_id + 1) << 1) | 1,
        };
        // Match the C benchmark's seed of 1 and its per-worker streams.
        rng.next_u32();
        let seed = 1u64.wrapping_add(worker_id.wrapping_mul(0x9E37_79B9_7F4A_7C15));
        rng.state = rng.state.wrapping_add(seed);
        rng.next_u32();
        rng
    }

    fn next_u32(&mut self) -> u32 {
        let old_state = self.state;
        self.state = old_state
            .wrapping_mul(6_364_136_223_846_793_005)
            .wrapping_add(self.increment);
        let xorshifted = (((old_state >> 18) ^ old_state) >> 27) as u32;
        xorshifted.rotate_right((old_state >> 59) as u32)
    }

    fn next_f64(&mut self) -> f64 {
        f64::from(self.next_u32()) * (1.0 / 4_294_967_296.0)
    }
}

struct Shared {
    startup: OnceLock<bool>,
    warmup: Barrier,
    cancelled: AtomicBool,
    total_inside: Mutex<f64>,
    chunk_size: usize
}

pub struct MonteSim {
    shared: Arc<Shared>,
    workers: Vec<JoinHandle<()>>,
    estimate_count: usize
}

fn worker_loop(shared: &Shared, worker_id: usize) {
    if !shared.startup.wait() {
        return;
    }

    let mut rng = Pcg32::for_worker(worker_id);
    // The first wait ends initialization. The second starts the timed work.
    shared.warmup.wait();
    shared.warmup.wait();
    if shared.cancelled.load(Ordering::Relaxed) {
        return;
    }
    let mut inside = 0u64;
    for _ in 0..shared.chunk_size {
        let x = rng.next_f64();
        let y = rng.next_f64();
        if x * x + y * y <= 1.0 {
            inside += 1;
        }
    }

    *shared.total_inside.lock().unwrap() += inside as f64;
}

impl MonteSim {
    pub fn new(estimate_count: usize, worker_count: usize) -> io::Result<Self> {
        if worker_count == 0 || estimate_count == 0 || !estimate_count.is_multiple_of(worker_count)
        {
            return Err(io::Error::new(
                io::ErrorKind::InvalidInput,
                "sample count must be positive and divisible by a positive worker count",
            ));
        }

        let mut workers = Vec::new();
        workers
            .try_reserve_exact(worker_count)
            .map_err(io::Error::other)?;
        let shared = Arc::new(Shared {
            startup: OnceLock::new(),
            warmup: Barrier::new(worker_count + 1),
            cancelled: AtomicBool::new(false),
            total_inside: Mutex::new(0.0),
            chunk_size: estimate_count / worker_count,
        });

        for worker_id in 0..worker_count {
            let worker_shared = Arc::clone(&shared);
            match thread::Builder::new().spawn(move || worker_loop(&worker_shared, worker_id)) {
                Ok(worker) => workers.push(worker),
                Err(error) => {
                    shared.startup.set(false).unwrap();
                    for worker in workers {
                        let _ = worker.join();
                    }
                    return Err(error);
                }
            }
        }
        shared.startup.set(true).unwrap();
        shared.warmup.wait();

        Ok(Self {
            shared,
            workers,
            estimate_count,
        })
    }

    pub fn estimate_pi(mut self) -> io::Result<f64> {
        self.shared.warmup.wait();
        let mut success = true;
        for worker in self.workers.drain(..) {
            success &= worker.join().is_ok();
        }
        if !success {
            return Err(io::Error::other("Monte Carlo worker panicked"));
        }
        let inside = *self.shared.total_inside.lock().unwrap();
        Ok(4.0 * inside / self.estimate_count as f64)
    }
}

impl Drop for MonteSim {
    fn drop(&mut self) {
        if !self.workers.is_empty() {
            self.shared.cancelled.store(true, Ordering::Relaxed);
            self.shared.warmup.wait();
            for worker in self.workers.drain(..) {
                let _ = worker.join();
            }
        }
    }
}
