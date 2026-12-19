<p align="center">
  <img src="logo.png" alt="logo" width="500" />
</p>
<p align="center">
  <a href="https://github.com/chocolacula/nanometric/actions/workflows/test.yml"><img src="https://github.com/chocolacula/nanometric/actions/workflows/test.yml/badge.svg" alt="Test"/></a>
  <a href="https://codecov.io/gh/chocolacula/nanometric"><img src="https://codecov.io/gh/chocolacula/nanometric/graph/badge.svg" alt="Coverage"/></a>
</p>

In-process metrics for HFT and other low-latency systems. Code records counters,
gauges and histograms, the library keeps them in memory. The client reads them
when it needs and decides where they go. There is no storage and no monitoring stack.

## Specification

Supports Linux, and macOS on Apple Silicon.

Each metric keeps its values on `128` bytes of its own. Two cores writing neighboring
64-byte lines can therefore still slow each other down, as if they shared one line.
**Intel's** optimization manual recommends 128-byte padding for that reason, and
`folly` and `crossbeam-rs` both use 128 on x86-64.

### Metric Types

- **Counter**: an unsigned 64-bit total that only grows.
- **Gauge**: a 64-bit float holding the last value set.
- **Histogram**: unsigned 64-bit samples.

A metric is identified by its name and labels. Labels are key and value strings, kept
in the order they were registered.

### Values

- **Counter**: the total since start. A counter registered with a `per`, second or minute,
  also has the rate added per that time over the interval.
- **Gauge**: the last value set.
- **Histogram**: count, average, p50, p90, p99 and maximum of the samples recorded in
  the interval only, so a spike leaves the percentiles when its interval ends. The
  interval is a fixed window from one `start_interval` to the next, not a sliding one.

### Units

Values are recorded in the unit of the metric, their text scales them.

| Unit | Recorded in | Scales to |
| --- | --- | --- |
| none | count | k, M, G |
| `ns` | nanoseconds | ns, µs, ms, s |
| `mb` | megabytes | MB, GB, TB |
| `bytes` | bytes | B, kB, MB, GB, TB |
| `pct` | percent | % |
| `c` | degrees Celsius | °C |

### API

Libraries expose functions with the same names and arguments.

```rust
let latency = nanometric::registry().histogram("gw_wakeup_to_publish_ns", Unit::Ns, &[]);
latency.record(17700);

let mut snapshot = Snapshot::default();
nanometric::registry().write_to(&mut snapshot);
```

```cpp
auto& latency = nanometric::registry().histogram("gw_wakeup_to_publish_ns", nanometric::Unit::kNs, {});
latency.record(17700);

nanometric::Snapshot snapshot;
nanometric::registry().write_to(snapshot);
```

- `registry()` returns the registry of the process, created on first use and never
  destroyed. An application registers every metric there. A `Registry` created on
  its own has metrics and intervals of its own.
- `counter`, `gauge` and `histogram` register a metric with its name, unit and
  labels, and return it. Registering the same name and labels again returns the same
  metric. A counter also takes its `per`, none by default. Registering them with
  another type, unit or `per` is an error. The registry owns
  its metrics. Registering searches every metric under a lock and slows down with many
  of them, so register once and keep what it returns, never per event.
- `add` on a counter, `set` on a gauge and `record` on a histogram may be called from
  any thread. They use atomic operations, never lock, allocate or make system calls.
- `write_to` fills a `Snapshot`, owned by the client, with an entry per metric:
  its name, labels and value. Counters, gauges and
  histograms are each in no specified order. A value is the numbers of the metric and
  its unit. It changes nothing in the registry, so any number of clients can call it.
  Filling a snapshot again from the same registry only updates the values and adds
  the metrics registered since, a snapshot filled by another registry is replaced
  whole.
- `start_interval` ends the current interval of every counter and histogram and starts
  a new one. The first interval starts when the registry is created. Without it values
  cover the time since start.

A sample recorded between `write_to` and `start_interval` may be counted in no
interval.

### Histogram Implementation

The bucket layout is [H2Histogram](https://h2histogram.org) with grouping power 4 over
the full `u64` range, 976 buckets.

- A value `v < 32` goes to bucket `v`.
- A larger value goes to bucket `(s << 4) + (v >> s)` with `s = floor(log2(v)) - 4`.
- Bucket `i >= 32`, with `g = i >> 4` and `h = i & 15`, holds the values from
  `2^(g+3) + h * 2^(g-1)` to `2^(g+3) + (h+1) * 2^(g-1) - 1`.

A histogram holds the bucket counts, the sum and the max, all `u64`. Its count `n` is
the sum of the bucket counts read.

The quantile `q` is the upper bound of the first bucket whose cumulative count exceeds
`floor(q * n)`, clamped to the max.
It is never below the exact value and at most 6.25% above it. The count, the average
and the max are exact.

| Operation | Cost |
| --- | --- |
| `record` | constant time: two atomic adds and an atomic max |
| `write_to` | one pass over the buckets of each histogram |
| `start_interval` | one store per bucket |
| memory | about 8 KB per histogram, fixed at registration |

Differences from H2:

- The grouping power and the value range are fixed. H2 configures both.
- H2 returns a quantile as a bucket range. Here it is the upper bound clamped to the
  exact max, so a quantile never under-reports and never exceeds the max.
- The exact sum and max are kept next to the buckets.

Trade-offs:

- Grouping power 7 would cut the error to 0.78% but needs 7424 buckets, about 58 KB
  per histogram.
- A lock would keep the buckets, the sum and the max exactly consistent in every
  `write_to`, but a recording thread would wait while it scans. Without it the
  count and the quantiles still agree, both come from the buckets read.
- One writer per metric would make `record` cheaper, but async runtimes move tasks
  between threads.

### Name Convention

Names are lowercase `snake_case`, start with the component and end with the unit,
like `sys_cpu_total_pct`. The library accepts any name, its own metrics,
the host gauges, follow this convention.

### Formatting

`format_to` and `format` produce:

- **Counter**: `720`, or `1.2 TB` with a unit. With a `per`: `720 · 2/s`,
  `1.2 TB · 0.4 MB/s` or `600 · 600/min`.
- **Gauge**: `34 %`.
- **Histogram**: `n 3 · avg 17.7 µs · p50 2.05 µs · p90 50 µs · p99 50 µs · max 50 µs`.
  An interval without samples is `n 0`.
- **Labels**: `venue=okx conn=1`, in the order they were registered.

A number is first scaled to the largest unit of its scale that it reaches, then
rounded to 3 significant digits with trailing zeros removed. Numbers of 100 and more
keep no decimals. Ties round to even. A named unit follows after a space, a k, M or G
follows without one.

### Host Metrics

A `Host` registers these metrics, each in the unit its name ends with, and `sample`
updates them from the operating system, Linux or macOS. Usage is the average since
the previous `sample`, or since the `Host` was created. The `bytes` are counters per
second, the rest are gauges.

Creating a `Host` fails when the sensor or the network interface is not on the
machine, and the error lists the names there are. The sensor is optional, without it
or with an empty name `sys_cpu_temp_c` is not registered.

| Name | Meaning |
| --- | --- |
| `sys_cpu_total_pct` | CPU usage of the whole machine, 100 % is the whole machine |
| `sys_cpu_process_pct` | CPU usage of this process, 100 % is the whole machine |
| `sys_cpu_temp_c` | temperature of specified sensor |
| `sys_ram_total_mb` | installed memory |
| `sys_ram_used_mb` | memory in use by the whole machine |
| `sys_ram_process_mb` | resident memory of this process |
| `sys_disk_read_bytes` | disk reads of the whole machine |
| `sys_disk_written_bytes` | disk writes of the whole machine |
| `sys_net_rx_bytes` | received on specified network interface |
| `sys_net_tx_bytes` | sent on specified network interface |

## Testing

`test/specs.json` holds scenarios and the rows they must produce. Both libraries
run every scenario in their tests and must match each row exactly, in any order. Each
scenario starts with an empty registry and records into its `steps`, one interval
each, `interval_s` seconds long and separated by `start_interval`. Its `expected` rows are the name, labels and value of
each entry `write_to` gives at the end of the last one, formatted.
Host metrics vary by machine, so the specs list only their names.
