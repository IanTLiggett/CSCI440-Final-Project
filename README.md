# CSCI440-final

A full report can be found at `data-analysis/analysis.ipynb`.
References can be found at `references.txt`.

## Run the C and Rust benchmarks

The C scripts run `make optimized` before each benchmark. I build the Rust project manually with the following cmd:

```bash
cargo build --locked --release --manifest-path rust-portion/Cargo.toml
```

Both projects provide `conway.sh`, `monte.sh`, and `matrix.sh`. The scripts run on Linux and use `sudo`, nice level `-20`, and CPUs `0,2,4`. They should be run from their respective project directories like so:

```bash
(cd c-portion && ./conway.sh noisy 100)
(cd rust-portion && ./conway.sh noisy 100)
(cd c-portion && ./monte.sh 5 1000000 5 2500000 ../monte.csv)
(cd rust-portion && ./monte.sh 5 1000000 5 2500000 ../monte.csv)
```

Use `[noisy] <count>` for a single run or `[noisy] <runs> <count> [<runs> <count> ...] <output-path>` to append runs to a CSV.

```bash
(cd c-portion && ./matrix.sh noisy 256)
(cd c-portion && ./matrix.sh 5 256 5 512 ../matrix.csv)
(cd rust-portion && ./matrix.sh 5 256 5 512 ../matrix.csv)
```

Use the following command to rebuild the report pdf from data-analysis/analysis.ipynb:

```bash
data-analysis/.venv/bin/python -m nbconvert   --to pdf   --no-input   --TagRemovePreprocessor.enabled=True   --TagRemovePreprocessor.remove_all_outputs_tags="['hide-table']"   data-analysis/analysis.ipynb
```
