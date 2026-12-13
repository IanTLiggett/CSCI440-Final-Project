mod timing;

use rust_portion::{conway::ConwaySim, matrix_multiplication::MatrixMult, montecarlo::MonteSim};
use std::env;
use std::ffi::{OsStr, OsString};
use std::fs::{self, OpenOptions};
use std::io::{self, BufWriter, Write};
use std::path::{Path, PathBuf};
use std::process::ExitCode;
use std::time::Instant;
use timing::{
    CpuStats, cpu_usage, print_cpu_usage, record_cpus, write_cpu_header, write_cpu_usage,
};

const WORKERS: usize = 3;
const CONWAY_WORDS: usize = 100;
const CONWAY_ROWS: usize = WORKERS * 1000;
const CONWAY_WARMUP_GENERATIONS: usize = 1000;
const MONTE_WARMUP_SAMPLES: usize = 1_000_000_000;
const MATRIX_WARMUP_SIDE: usize = 667 * WORKERS;

#[derive(Clone, Copy)]
enum Algorithm {
    Conway,
    Monte,
    Matrix,
}

struct Options {
    algorithm: Algorithm,
    noisy: bool,
    groups: Vec<(usize, usize)>,
    runs: usize,
    output_path: Option<PathBuf>,
}

fn positive_count(arg: &OsStr) -> Option<usize> {
    let arg = arg.to_str()?;
    if !arg.bytes().all(|byte| byte.is_ascii_digit()) {
        return None;
    }
    arg.parse().ok().filter(|&count| count > 0)
}

fn parse_args(args: &[OsString]) -> Result<Options, &'static str> {
    let Some((algorithm, mut counts)) = args.split_first() else {
        return Err("Expected an algorithm and a count.");
    };
    let algorithm = match algorithm.to_str() {
        Some("conway") => Algorithm::Conway,
        Some("monte") => Algorithm::Monte,
        Some("matrix") => Algorithm::Matrix,
        _ => return Err("Unknown algorithm."),
    };
    let noisy = counts.first().is_some_and(|arg| arg == "noisy");
    if noisy {
        counts = &counts[1..];
    }
    if counts.is_empty() || counts.len().is_multiple_of(2) {
        return Err("Expected a single count or <runs> <count> pairs followed by an output path.");
    }

    let batch = counts.len() > 1;
    let output_path = batch.then(|| {
        let (path, groups) = counts.split_last().unwrap();
        counts = groups;
        PathBuf::from(path)
    });

    let max_count = match algorithm {
        Algorithm::Conway => usize::MAX,
        Algorithm::Monte | Algorithm::Matrix => usize::MAX / WORKERS,
    };
    let mut groups = Vec::new();
    let mut runs = 0usize;
    for group in counts.chunks(if batch { 2 } else { 1 }) {
        let group_runs = if batch {
            positive_count(&group[0])
                .ok_or("Each run total must be a positive decimal integer in range.")?
        } else {
            1
        };
        runs = runs
            .checked_add(group_runs)
            .ok_or("Each run total must be a positive decimal integer in range.")?;
        let count = positive_count(group.last().unwrap())
            .filter(|&count| count <= max_count)
            .ok_or("Each count must be a positive decimal integer in range.")?;
        let count = match algorithm {
            Algorithm::Matrix => count * WORKERS,
            _ => count,
        };
        groups.push((group_runs, count));
    }

    Ok(Options {
        algorithm,
        noisy,
        groups,
        runs,
        output_path,
    })
}

enum Outcome {
    Conway { cells: f64 },
    Monte { samples: usize, estimate: f64 },
    Matrix,
}

struct RunStats {
    count: usize,
    init_seconds: f64,
    sim_seconds: f64,
    outcome: Outcome,
    cpu: CpuStats,
}

impl RunStats {
    fn print(&self) {
        println!(
            "System CPUs reported: {}",
            self.cpu.iter().flatten().count()
        );
        let time_label = match self.outcome {
            Outcome::Matrix => {
                let side = self.count;
                println!("Matrix A: {side}x{side}");
                println!("Matrix B: {side}x{side}");
                "Calculation"
            }
            _ => "Simulation",
        };
        println!("Initialization time: {:.6}", self.init_seconds);
        println!("{time_label} time: {:.6}", self.sim_seconds);
        match self.outcome {
            Outcome::Conway { cells } => {
                println!("Cell updates / second: {:.6}", cells / self.sim_seconds);
            }
            Outcome::Monte { estimate, .. } => println!("Estimate: {estimate:.6}"),
            Outcome::Matrix => {}
        }
        print_cpu_usage(&self.cpu);
    }

    fn write_csv(&self, csv: &mut impl Write) -> io::Result<()> {
        let Self {
            count,
            init_seconds,
            sim_seconds,
            ..
        } = *self;
        write!(csv, "Rust,")?;
        match self.outcome {
            Outcome::Conway { cells } => {
                let rate = cells / sim_seconds;
                write!(
                    csv,
                    "{count},{init_seconds:.9},{sim_seconds:.9},{cells:.0},{rate}"
                )?;
            }
            Outcome::Monte { samples, estimate } => {
                write!(
                    csv,
                    "{count},{samples},{init_seconds:.9},{sim_seconds:.9},{estimate}"
                )?;
            }
            Outcome::Matrix => {
                write!(
                    csv,
                    "{count},{count},{count},{count},{init_seconds:.9},{sim_seconds:.9}"
                )?;
            }
        }
        write_cpu_usage(csv, &self.cpu)?;
        writeln!(csv)
    }
}

fn measure(
    count: usize,
    init_seconds: f64,
    simulate: impl FnOnce() -> io::Result<Outcome>,
) -> io::Result<RunStats> {
    let cpu_start = record_cpus()?;
    let start = Instant::now();
    let outcome = simulate()?;
    let sim_seconds = start.elapsed().as_secs_f64();
    let cpu_end = record_cpus()?;
    Ok(RunStats {
        count,
        init_seconds,
        sim_seconds,
        outcome,
        cpu: cpu_usage(cpu_start, cpu_end),
    })
}

impl Algorithm {
    fn warmup(self) -> io::Result<()> {
        match self {
            Self::Conway => {
                let mut sim = ConwaySim::new(CONWAY_WORDS, CONWAY_ROWS, WORKERS, false)?;
                sim.simulate(CONWAY_WARMUP_GENERATIONS);
            }
            Self::Monte => {
                let samples = MONTE_WARMUP_SAMPLES - MONTE_WARMUP_SAMPLES % WORKERS;
                if let Ok(status) = fs::read_to_string("/proc/self/status")
                    && let Some(cpus) = status
                        .lines()
                        .find_map(|line| line.strip_prefix("Cpus_allowed_list:"))
                {
                    eprintln!("Benchmark CPU affinity: {}", cpus.trim());
                }
                eprintln!("Monte Carlo warmup: {samples} samples across {WORKERS} workers.");
                if cfg!(debug_assertions) {
                    eprintln!("The warmup can take several minutes in the default build.");
                }
                let start = Instant::now();
                MonteSim::new(samples, WORKERS)?.estimate_pi()?;
                eprintln!(
                    "Monte Carlo warmup finished in {:.1}s.",
                    start.elapsed().as_secs_f64()
                );
            }
            Self::Matrix => {
                let side = MATRIX_WARMUP_SIDE;
                MatrixMult::new(side, side, side, WORKERS)?.matrix_process()?;
            }
        }
        Ok(())
    }

    fn run(self, count: usize) -> io::Result<RunStats> {
        match self {
            Self::Conway => {
                let start = Instant::now();
                let mut sim = ConwaySim::new(CONWAY_WORDS, CONWAY_ROWS, WORKERS, false)?;
                for y in 20..23 {
                    for x in 20..23 {
                        sim.set_cell(x, y);
                    }
                }
                let init_seconds = start.elapsed().as_secs_f64();
                let cells = (CONWAY_WORDS * 64 * CONWAY_ROWS) as f64 * count as f64;
                measure(count, init_seconds, || {
                    sim.simulate(count);
                    Ok(Outcome::Conway { cells })
                })
            }
            Self::Monte => {
                let samples = count * WORKERS;
                let start = Instant::now();
                let sim = MonteSim::new(samples, WORKERS)?;
                let init_seconds = start.elapsed().as_secs_f64();
                measure(count, init_seconds, || {
                    let estimate = sim.estimate_pi()?;
                    Ok(Outcome::Monte { samples, estimate })
                })
            }
            Self::Matrix => {
                let start = Instant::now();
                let mut mult = MatrixMult::new(count, count, count, WORKERS)?;
                let init_seconds = start.elapsed().as_secs_f64();
                measure(count, init_seconds, || {
                    mult.matrix_process()?;
                    Ok(Outcome::Matrix)
                })
            }
        }
    }
}

fn append_csv(path: &Path, algorithm: Algorithm, stats: &[RunStats]) -> io::Result<()> {
    let file = OpenOptions::new().create(true).append(true).open(path)?;
    file.lock()?;
    let empty = file.metadata()?.len() == 0;
    let mut csv = BufWriter::new(file);
    if empty {
        let columns = match algorithm {
            Algorithm::Conway => {
                "generations,init_seconds,sim_seconds,cells_calculated,cells_per_second"
            }
            Algorithm::Monte => {
                "samples_per_worker,samples_calculated,init_seconds,sim_seconds,pi_estimate"
            }
            Algorithm::Matrix => "a_rows,a_cols,b_rows,b_cols,init_seconds,calc_seconds",
        };
        write!(csv, "language,{columns}")?;
        write_cpu_header(&mut csv)?;
        writeln!(csv)?;
    }
    for run in stats {
        run.write_csv(&mut csv)?;
    }
    csv.flush()
}

fn run_benchmark(options: Options) -> Result<(), Box<dyn std::error::Error>> {
    let mut stats = Vec::new();
    stats.try_reserve_exact(options.runs)?;
    options
        .algorithm
        .warmup()
        .map_err(|error| format!("Warmup failed: {error}"))?;
    for (runs, count) in options.groups {
        for _ in 0..runs {
            let run = options.algorithm.run(count)?;
            if options.noisy {
                run.print();
            }
            stats.push(run);
        }
    }
    if let Some(path) = options.output_path {
        append_csv(&path, options.algorithm, &stats)
            .map_err(|error| format!("{}: {error}", path.display()))?;
    }
    Ok(())
}

fn main() -> ExitCode {
    let mut args = env::args_os();
    let program = args.next().unwrap_or_default();
    let options = match parse_args(&args.collect::<Vec<_>>()) {
        Ok(options) => options,
        Err(error) => {
            let program = program.to_string_lossy();
            eprintln!(
                "{error}\nUsage: {program} <conway|monte|matrix> [noisy] <count>\n       \
                 {program} <conway|monte|matrix> [noisy] <runs> <count> [<runs> <count> ...] <output-path>"
            );
            return ExitCode::FAILURE;
        }
    };
    match run_benchmark(options) {
        Ok(()) => ExitCode::SUCCESS,
        Err(error) => {
            eprintln!("{error}");
            ExitCode::FAILURE
        }
    }
}
