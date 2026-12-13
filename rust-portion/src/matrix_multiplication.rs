use std::io;
use std::sync::{
    Arc, Barrier, OnceLock,
    atomic::{AtomicBool, Ordering},
};
use std::thread::{self, JoinHandle};

struct Shared {
    matrix_a: Vec<f64>,
    matrix_b: Vec<f64>,
    shared_axis: usize,
    width_b: usize,

    startup: OnceLock<bool>,
    warmup: Barrier,
    cancelled: AtomicBool,
}

pub struct MatrixMult {
    shared: Arc<Shared>,
    workers: Vec<JoinHandle<Vec<f64>>>,
    matrix_c: Vec<Vec<f64>>,
}

fn allocate_matrix(rows: usize, cols: usize, fill: impl FnMut() -> f64) -> io::Result<Vec<f64>> {
    let elements = rows
        .checked_mul(cols)
        .ok_or_else(|| io::Error::new(io::ErrorKind::InvalidInput, "matrix dimensions overflow"))?;
    let mut matrix = Vec::new();
    matrix
        .try_reserve_exact(elements)
        .map_err(io::Error::other)?;
    matrix.resize_with(elements, fill);
    Ok(matrix)
}

fn worker_loop(shared: &Shared, start: usize, end: usize, output: &mut [f64]) {
    if !shared.startup.wait() {
        return;
    }

    shared.warmup.wait();
    shared.warmup.wait();
    if shared.cancelled.load(Ordering::Relaxed) {
        return;
    }

    let axis = shared.shared_axis;
    let width = shared.width_b;
    let input = &shared.matrix_a[start * axis..end * axis];
    for (row_a, row_c) in input.chunks_exact(axis).zip(output.chunks_exact_mut(width)) {
        for (&a, row_b) in row_a.iter().zip(shared.matrix_b.chunks_exact(width)) {
            for (c, &b) in row_c.iter_mut().zip(row_b) {
                *c += a * b;
            }
        }
    }
}

impl MatrixMult {
    pub fn new(
        height_a: usize,
        shared_axis: usize,
        width_b: usize,
        worker_count: usize,
    ) -> io::Result<Self> {
        if !height_a.is_multiple_of(worker_count) {
            return Err(io::Error::new(
                io::ErrorKind::InvalidInput,
                "matrix A row count must be divisible by worker count",
            ));
        }

        let mut workers = Vec::new();
        workers.try_reserve_exact(worker_count).map_err(io::Error::other)?;

        // Match C's seeded generator and continue the same stream from A into B.
        let mut state = 1u32;
        let mut next_value = || {
            state = state.wrapping_mul(1_664_525).wrapping_add(1_013_904_223);
            f64::from((state >> 24) + 1)
        };
        let matrix_a = allocate_matrix(height_a, shared_axis, &mut next_value)?;
        let matrix_b = allocate_matrix(shared_axis, width_b, next_value)?;

        let rows_per_worker = height_a / worker_count;
        let mut matrix_c = Vec::new();
        matrix_c.try_reserve_exact(worker_count).map_err(io::Error::other)?;
        for _ in 0..worker_count {
            matrix_c.push(allocate_matrix(rows_per_worker, width_b, || 0.0)?);
        }

        let shared = Arc::new(Shared {
            matrix_a,
            matrix_b,
            shared_axis,
            width_b,
            startup: OnceLock::new(),
            warmup: Barrier::new(worker_count + 1),
            cancelled: AtomicBool::new(false),
        });

        let mut start = 0;
        for output in &mut matrix_c {
            let end = start + rows_per_worker;
            let worker_shared = Arc::clone(&shared);
            let mut output = std::mem::take(output);
            match thread::Builder::new().spawn(move || {
                worker_loop(&worker_shared, start, end, &mut output);
                output
            }) {
                Ok(worker) => workers.push(worker),
                Err(error) => {
                    shared.startup.set(false).unwrap();
                    for worker in workers {
                        let _ = worker.join();
                    }
                    return Err(error);
                }
            }
            start = end;
        }

        shared.startup.set(true).unwrap();
        shared.warmup.wait();

        Ok(Self {
            shared,
            workers,
            matrix_c,
        })
    }

    pub fn matrix_process(&mut self) -> io::Result<()> {
        if self.workers.is_empty() {
            return Err(io::Error::other("matrix multiplication already finished"));
        }

        self.shared.warmup.wait();
        let mut success = true;
        for (worker, output) in self.workers.drain(..).zip(&mut self.matrix_c) {
            match worker.join() {
                Ok(result) => *output = result,
                Err(_) => success = false,
            }
        }
        if !success {
            return Err(io::Error::other("matrix worker panicked"));
        }
        Ok(())
    }
}

impl Drop for MatrixMult {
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
