use std::cell::UnsafeCell;
use std::io::{self, Write};
use std::slice;
use std::sync::{
    Arc, Barrier, OnceLock,
    atomic::{AtomicBool, Ordering},
};
use std::thread::{self, JoinHandle};

#[inline]
fn half_adder(a: u64, b: u64) -> (u64, u64) {
    (a ^ b, a & b)
}

#[inline]
fn full_adder(a: u64, b: u64, carry_in: u64) -> (u64, u64) {
    let sum = a ^ b;
    (sum ^ carry_in, (a & b) | (sum & carry_in))
}

#[allow(clippy::too_many_arguments)]
#[inline]
fn step_64(center: u64, nw: u64, n: u64, ne: u64, w: u64, e: u64, sw: u64, s: u64, se: u64) -> u64 {
    let (s0, c0) = full_adder(nw, n, ne);
    let (s1, c1) = full_adder(w, e, sw);
    let (s2, c2) = half_adder(s, se);

    let (b0, c3) = full_adder(s0, s1, s2);
    let (s3, c4) = full_adder(c0, c1, c2);
    let (b1, c5) = half_adder(s3, c3);
    let (b2, b3) = half_adder(c4, c5);

    !b3 & !b2 & b1 & (b0 | center)
}

fn compute_rows(
    source: &[u64],
    destination: &mut [u64],
    start_row: usize,
    stride: usize,
    active_words: usize,
) {
    for (offset, dst) in destination.chunks_exact_mut(stride).enumerate() {
        let y = start_row + offset;
        let up = &source[(y - 1) * stride..y * stride];
        let mid = &source[y * stride..(y + 1) * stride];
        let down = &source[(y + 1) * stride..(y + 2) * stride];

        let (mut up_l, mut up_c) = (up[0], up[1]);
        let (mut mid_l, mut mid_c) = (mid[0], mid[1]);
        let (mut down_l, mut down_c) = (down[0], down[1]);

        let right_words = 2..active_words + 2;
        let neighbors = up[right_words.clone()]
            .iter()
            .zip(&mid[right_words.clone()])
            .zip(&down[right_words]);
        for (dst_word, ((&up_r, &mid_r), &down_r)) in
            dst[1..active_words + 1].iter_mut().zip(neighbors)
        {
            let nw = (up_c >> 1) | (up_l << 63);
            let n = up_c;
            let ne = (up_c << 1) | (up_r >> 63);

            let w = (mid_c >> 1) | (mid_l << 63);
            let e = (mid_c << 1) | (mid_r >> 63);

            let sw = (down_c >> 1) | (down_l << 63);
            let s = down_c;
            let se = (down_c << 1) | (down_r >> 63);

            *dst_word = step_64(mid_c, nw, n, ne, w, e, sw, s, se);

            (up_l, up_c) = (up_c, up_r);
            (mid_l, mid_c) = (mid_c, mid_r);
            (down_l, down_c) = (down_c, down_r);
        }
    }
}

#[repr(C, align(64))]
struct AlignedBlock([u64; 8]);

struct Board(Vec<UnsafeCell<AlignedBlock>>);

// SAFETY: Board exposes only a raw pointer. The barriers separate seeding and
// reading from worker writes, and workers write disjoint rows in the other board.
unsafe impl Sync for Board {}

impl Board {
    fn new(block_count: usize) -> io::Result<Self> {
        let mut blocks = Vec::new();
        blocks
            .try_reserve_exact(block_count)
            .map_err(io::Error::other)?;
        blocks.resize_with(block_count, || UnsafeCell::new(AlignedBlock([0; 8])));
        Ok(Self(blocks))
    }

    fn as_ptr(&self) -> *mut u64 {
        // UnsafeCell has its inner type's layout. Each C-layout block starts
        // with its array, and the 64-byte array fills the entire block.
        UnsafeCell::raw_get(self.0.as_ptr()).cast()
    }

    fn len_words(&self) -> usize {
        self.0.len() * 8
    }
}

struct Shared {
    boards: [Board; 2],
    stride: usize,
    active_words: usize,
    startup: OnceLock<bool>,
    start: Barrier,
    end: Barrier,
    shutdown: AtomicBool,
}

fn worker_loop(shared: &Shared, start_row: usize, row_count: usize) {
    if !*shared.startup.wait() {
        return;
    }

    let mut current = 0;
    let start_word = start_row * shared.stride;
    let word_count = row_count * shared.stride;

    loop {
        shared.start.wait();
        if shared.shutdown.load(Ordering::Relaxed) {
            break;
        }

        let source = &shared.boards[current];
        let destination = &shared.boards[1 - current];

        unsafe {
            let source = slice::from_raw_parts(source.as_ptr(), source.len_words());
            let destination =
                slice::from_raw_parts_mut(destination.as_ptr().add(start_word), word_count);
            compute_rows(
                source,
                destination,
                start_row,
                shared.stride,
                shared.active_words,
            );
        }

        shared.end.wait();
        current = 1 - current;
    }
}

pub struct ConwaySim {
    shared: Arc<Shared>,
    workers: Vec<JoinHandle<()>>,
    current: usize,
    active_rows: usize,
    debug: bool,
}

impl ConwaySim {
    pub fn new(row_words: usize, row_count: usize, worker_count: usize, debug: bool) -> io::Result<Self> {
        if worker_count == 0 || !row_count.is_multiple_of(worker_count) {
            return Err(io::Error::new(
                io::ErrorKind::InvalidInput,
                "row count must be evenly divisible by a positive worker count",
            ));
        }

        let invalid_size = || io::Error::new(io::ErrorKind::InvalidInput, "board dimensions overflow");
        let raw_words = row_words.checked_add(2).ok_or_else(invalid_size)?;
        let row_blocks = raw_words.div_ceil(8);
        let stride = row_blocks.checked_mul(8).ok_or_else(invalid_size)?;
        let total_rows = row_count.checked_add(2).ok_or_else(invalid_size)?;
        let block_count = total_rows
            .checked_mul(row_blocks)
            .ok_or_else(invalid_size)?;
        row_words.checked_mul(64).ok_or_else(invalid_size)?;
        let participants = worker_count.checked_add(1).ok_or_else(invalid_size)?;

        let shared = Arc::new(Shared {
            boards: [Board::new(block_count)?, Board::new(block_count)?],
            stride,
            active_words: row_words,
            startup: OnceLock::new(),
            start: Barrier::new(participants),
            end: Barrier::new(participants),
            shutdown: AtomicBool::new(false),
        });

        let mut workers = Vec::new();
        workers.try_reserve_exact(worker_count).map_err(io::Error::other)?;

        let rows_per_worker = row_count / worker_count;
        for i in 0..worker_count {
            let worker_shared = Arc::clone(&shared);
            let start_row = 1 + i * rows_per_worker;
            match thread::Builder::new().spawn(move || worker_loop(&worker_shared, start_row, rows_per_worker)) {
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

        Ok(Self {
            shared,
            workers,
            current: 0,
            active_rows: row_count,
            debug,
        })
    }

    /// Marks an active cell alive.
    pub fn set_cell(&mut self, x: usize, y: usize) {
        assert!(x < self.shared.active_words * 64 && y < self.active_rows);
        let word_index = (y + 1) * self.shared.stride + x / 64 + 1;
        let bit_mask = 1u64 << (63 - (x % 64));

        // SAFETY: The cell is in bounds and workers wait at the start barrier
        // whenever the coordinator can seed the board.
        unsafe {
            *self.shared.boards[self.current].as_ptr().add(word_index) |= bit_mask;
        }
    }

    /// Advances the board using the workers created during initialization.
    pub fn simulate(&mut self, generations: usize) {
        if self.debug {
            println!("Beginning simulation of {generations} generations");
        }

        for generation in 0..generations {
            self.shared.start.wait();
            self.shared.end.wait();
            self.current = 1 - self.current;

            if self.debug {
                println!("Completed generation {generation}");
            }
        }

        if self.debug {
            println!("Finished simulation of {generations} generations");
        }
    }

    pub fn print(&self, mut output: impl Write) -> io::Result<()> {
        let board = &self.shared.boards[self.current];
        let words = unsafe { slice::from_raw_parts(board.as_ptr(), board.len_words()) };

        for y in 0..self.active_rows {
            let start = (y + 1) * self.shared.stride + 1;
            for &word in &words[start..start + self.shared.active_words] {
                for bit in (0..64).rev() {
                    let cell = if (word >> bit) & 1 == 1 { b'#' } else { b'.' };
                    output.write_all(&[cell])?;
                }
            }
            output.write_all(b"\n")?;
        }
        output.flush()
    }
}

impl Drop for ConwaySim {
    fn drop(&mut self) {
        if self.debug {
            println!("Beginning destruction of simulation");
        }

        self.shared.shutdown.store(true, Ordering::Relaxed);
        self.shared.start.wait();
        for worker in self.workers.drain(..) {
            let _ = worker.join();
        }

        if self.debug {
            println!("Finished destruction of simulation");
        }
    }
}
