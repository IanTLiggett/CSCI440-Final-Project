use std::fs::File;
use std::io::{self, BufRead, BufReader, Write};

const LOGICAL_CPUS: usize = 6;
const CPU_FIELDS: [&str; 8] = ["us", "ni", "sy", "id", "wa", "hi", "si", "st"];
type CpuCounters = [u64; CPU_FIELDS.len()];
pub type CpuSnapshot = [Option<CpuCounters>; LOGICAL_CPUS];

pub fn record_cpus() -> io::Result<CpuSnapshot> {
    let mut cpus = [None; LOGICAL_CPUS];
    let mut reader = BufReader::new(File::open("/proc/stat")?);
    let mut line = String::new();
    reader.read_line(&mut line)?; // Skip the aggregate CPU row.

    loop {
        line.clear();
        reader.read_line(&mut line)?;
        let mut fields = line.split_ascii_whitespace();
        let Some(cpu) = fields
            .next()
            .and_then(|name| name.strip_prefix("cpu"))
            .and_then(|id| id.parse::<usize>().ok())
        else {
            break;
        };
        if cpu >= LOGICAL_CPUS {
            break;
        }

        let mut counters = [0; CPU_FIELDS.len()];
        for (counter, field) in counters.iter_mut().zip(fields) {
            *counter = field.parse().map_err(io::Error::other)?;
        }
        cpus[cpu] = Some(counters);
    }

    Ok(cpus)
}

#[derive(Clone, Copy)]
pub struct CpuUsage {
    ticks: u64,
    percentages: [f64; CPU_FIELDS.len()],
}

pub type CpuStats = [Option<CpuUsage>; LOGICAL_CPUS];

pub fn cpu_usage(start: CpuSnapshot, end: CpuSnapshot) -> CpuStats {
    std::array::from_fn(|cpu| {
        let (start, end) = start[cpu].zip(end[cpu])?;
        let deltas: CpuCounters =
            std::array::from_fn(|field| end[field].wrapping_sub(start[field]));
        let ticks = deltas.into_iter().fold(0u64, u64::wrapping_add);
        Some(CpuUsage {
            ticks,
            percentages: deltas.map(|delta| 100.0 * delta as f64 / ticks as f64),
        })
    })
}

pub fn print_cpu_usage(stats: &CpuStats) {
    for (cpu, usage) in stats.iter().enumerate() {
        if let Some(usage) = usage {
            println!("cpu{cpu}: {} ticks", usage.ticks);
            let fields = CPU_FIELDS
                .iter()
                .zip(usage.percentages)
                .map(|(field, value)| format!("{field}: {value:.2}%"))
                .collect::<Vec<_>>();
            println!("{}", fields.join(", "));
        }
    }
}

pub fn write_cpu_header(csv: &mut impl Write) -> io::Result<()> {
    for cpu in 0..LOGICAL_CPUS {
        for field in CPU_FIELDS {
            write!(csv, ",sim_cpu{cpu}_{field}_pct")?;
        }
        write!(csv, ",sim_cpu{cpu}_ticks")?;
    }
    Ok(())
}

pub fn write_cpu_usage(csv: &mut impl Write, stats: &CpuStats) -> io::Result<()> {
    for usage in stats {
        match usage {
            Some(usage) if usage.ticks > 0 => {
                for value in usage.percentages {
                    write!(csv, ",{value:.2}")?;
                }
                write!(csv, ",{}", usage.ticks)?;
            }
            Some(_) => write!(csv, ",,,,,,,,,0")?,
            None => write!(csv, ",,,,,,,,,")?,
        }
    }
    Ok(())
}
