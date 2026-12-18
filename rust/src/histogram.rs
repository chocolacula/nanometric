use std::sync::atomic::{AtomicU64, Ordering::Relaxed};

use crate::{Labels, Metric, Padded, Unit};

const POWER: u32 = 4;

/// Values below it have a bucket each.
const EXACT: u64 = 2 << POWER;
const BUCKETS: usize = 976;

/// Of the samples recorded in the interval only.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Value {
  pub unit: Unit,
  pub count: u64,
  pub avg: f64,
  pub p50: u64,
  pub p90: u64,
  pub p99: u64,
  pub max: u64,
}

impl Value {
  pub fn format_to(&self, text: &mut String) {
    text.push_str("n ");
    Unit::None.format_to(self.count as f64, text);
    if self.count == 0 {
      return;
    }
    let quantities = [
      ("avg", self.avg),
      ("p50", self.p50 as f64),
      ("p90", self.p90 as f64),
      ("p99", self.p99 as f64),
      ("max", self.max as f64),
    ];
    for (name, x) in quantities {
      text.push_str(" · ");
      text.push_str(name);
      text.push(' ');
      self.unit.format_to(x, text);
    }
  }

  pub fn format(&self) -> String {
    let mut text = String::new();
    self.format_to(&mut text);
    text
  }
}

/// Unsigned samples in H2 buckets, as `README.md` specifies.
#[repr(align(128))]
pub struct Histogram {
  name: String,
  labels: Labels,
  unit: Unit,
  buckets: Padded<[AtomicU64; BUCKETS]>,
  sum: AtomicU64,
  max: AtomicU64,
}

impl Metric for Histogram {
  type Value = Value;

  fn new(name: &str, unit: Unit, labels: &[(&str, &str)]) -> Self {
    Self {
      name: name.to_string(),
      labels: Labels::new(labels),
      unit,
      buckets: Padded([const { AtomicU64::new(0) }; BUCKETS]),
      sum: AtomicU64::new(0),
      max: AtomicU64::new(0),
    }
  }

  fn name(&self) -> &str {
    &self.name
  }

  fn labels(&self) -> &Labels {
    &self.labels
  }

  fn unit(&self) -> Unit {
    self.unit
  }

  fn value(&self) -> Value {
    let counts: [u64; BUCKETS] = std::array::from_fn(|i| self.buckets[i].load(Relaxed));
    let sum = self.sum.load(Relaxed);
    let max = self.max.load(Relaxed);
    // The count is taken from the buckets read, so a record racing this read cannot
    // push a quantile past the last bucket.
    let n: u64 = counts.iter().sum();
    let quantile = |q: f64| {
      let rank = (q * n as f64) as u64;
      let mut cumulative = 0;
      for (i, c) in counts.iter().enumerate() {
        cumulative += c;
        if cumulative > rank {
          return Self::upper(i).min(max);
        }
      }
      0
    };
    Value {
      unit: self.unit,
      count: n,
      avg: if n == 0 { 0.0 } else { sum as f64 / n as f64 },
      p50: quantile(0.5),
      p90: quantile(0.9),
      p99: quantile(0.99),
      max,
    }
  }
}

impl Histogram {
  /// Safe from any thread, never locks.
  pub fn record(&self, value: u64) {
    self.buckets[Self::index(value)].fetch_add(1, Relaxed);
    self.sum.fetch_add(value, Relaxed);
    self.max.fetch_max(value, Relaxed);
  }

  /// A value recorded during the call may be counted in part.
  pub(crate) fn start_interval(&self) {
    for bucket in self.buckets.iter() {
      bucket.store(0, Relaxed);
    }
    self.sum.store(0, Relaxed);
    self.max.store(0, Relaxed);
  }

  fn index(value: u64) -> usize {
    if value < EXACT {
      return value as usize;
    }
    let shift = value.ilog2() - POWER;
    ((shift << POWER) as u64 + (value >> shift)) as usize
  }

  /// The largest value of bucket `i`.
  fn upper(i: usize) -> u64 {
    let i = i as u64;
    if i < EXACT {
      return i;
    }
    let group = (i >> POWER) as u32;
    let step = 1u64 << (group - 1);
    let lower = (1u64 << (group + 3)) + (i & 15) * step;
    lower + (step - 1)
  }
}

#[cfg(test)]
mod tests {
  use super::{BUCKETS, Histogram};
  use crate::{Registry, Snapshot, Unit};

  #[test]
  fn buckets() {
    let cases = [
      ("zero", 0, 0, 0),
      ("last exact", 31, 31, 31),
      ("first shared", 32, 32, 33),
      ("shares with 32", 33, 32, 33),
      ("next after 32", 34, 33, 35),
      ("power of two", 1024, 112, 1087),
      ("max", u64::MAX, BUCKETS - 1, u64::MAX),
    ];
    for (name, value, expected_index, expected_upper) in cases {
      let index = Histogram::index(value);
      assert_eq!(
        (index, Histogram::upper(index)),
        (expected_index, expected_upper),
        "{name}"
      );
    }
  }

  #[test]
  fn bounds_meet() {
    for i in 1..BUCKETS {
      assert_eq!(
        Histogram::index(Histogram::upper(i - 1) + 1),
        i,
        "bucket {i} starts after {}",
        i - 1
      );
    }
  }

  #[test]
  fn values() {
    let cases = [
      ("empty", &[][..], (0, 0.0, 0, 0, 0, 0)),
      ("one", &[5], (1, 5.0, 5, 5, 5, 5)),
      // 32 shares its bucket with 33, the bound is clamped to the max.
      ("clamped to the max", &[32], (1, 32.0, 32, 32, 32, 32)),
      // 2000 falls in the bucket of 1984 to 2047.
      (
        "upper bound of the bucket",
        &[1000, 2000, 50000],
        (3, 53000.0 / 3.0, 2047, 50000, 50000, 50000),
      ),
    ];
    for (name, samples, expected) in cases {
      let registry = Registry::new();
      let histogram = registry.histogram("gw_batch", Unit::None, &[]);
      for &sample in samples {
        histogram.record(sample);
      }
      let mut snapshot = Snapshot::default();
      registry.write_to(&mut snapshot);
      let v = &snapshot.histograms()[0].value;
      assert_eq!(
        (v.count, v.avg, v.p50, v.p90, v.p99, v.max),
        expected,
        "{name}"
      );
    }
  }
}
