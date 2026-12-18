//! Counters, gauges and histograms kept in memory, as `README.md` specifies.

pub mod counter;
pub mod gauge;
pub mod histogram;
pub mod host;
mod labels;
mod snapshot;
mod unit;

use std::ops::Deref;
use std::sync::atomic::{AtomicU64, Ordering::Relaxed};
use std::sync::{Arc, Mutex, OnceLock};
use std::time::{Duration, Instant};

pub use counter::{Counter, Per};
pub use gauge::Gauge;
pub use histogram::Histogram;
pub use host::Host;
pub use labels::{Label, Labels};
pub use snapshot::{Entry, Snapshot};
pub use unit::Unit;

/// On cache lines of its own, so threads writing its neighbors do not slow each other
/// down. 128 bytes is the pair of 64-byte cache lines x86 fetches together.
#[derive(Default)]
#[repr(align(128))]
struct Padded<T>(T);

impl<T> Deref for Padded<T> {
  type Target = T;

  fn deref(&self) -> &T {
    &self.0
  }
}

/// A counter, a gauge or a histogram, as the registry holds them.
trait Metric {
  type Value;

  fn new(name: &str, unit: Unit, labels: &[(&str, &str)]) -> Self;
  fn name(&self) -> &str;
  fn labels(&self) -> &Labels;
  fn unit(&self) -> Unit;
  fn value(&self) -> Self::Value;

  fn is(&self, name: &str, labels: &[(&str, &str)]) -> bool {
    self.name() == name && self.labels().is(labels)
  }
}

/// The registry of the process, created on first use.
pub fn registry() -> &'static Registry {
  static REGISTRY: OnceLock<Registry> = OnceLock::new();
  REGISTRY.get_or_init(Registry::new)
}

/// Holds metrics and their current interval. An application uses the one `registry()`
/// returns. Recording into a metric never locks.
pub struct Registry {
  clock: Box<dyn Fn() -> Duration + Send + Sync>,

  /// Unique in the process, never zero.
  id: u64,
  state: Mutex<State>,
}

struct State {
  interval_start: Duration,

  // A handle is an `Arc`, so every metric is an allocation of its own.
  // Only reading all metrics follows a pointer per metric.
  //
  // Fixed blocks leaked with `Box::leak` would lay metrics side by,
  // but the metrics of a registry would then outlive it.
  counters: Vec<Arc<Counter>>,
  gauges: Vec<Arc<Gauge>>,
  histograms: Vec<Arc<Histogram>>,
}

impl Default for Registry {
  fn default() -> Self {
    Self::new()
  }
}

impl Registry {
  pub fn new() -> Self {
    let start = Instant::now();
    Self::with_clock(move || start.elapsed())
  }

  /// `clock` returns the time since any fixed moment, interval lengths are measured with it.
  pub fn with_clock(clock: impl Fn() -> Duration + Send + Sync + 'static) -> Self {
    static LAST: AtomicU64 = AtomicU64::new(0);
    let interval_start = clock();
    Self {
      clock: Box::new(clock),
      id: LAST.fetch_add(1, Relaxed) + 1,
      state: Mutex::new(State {
        interval_start,
        counters: Vec::new(),
        gauges: Vec::new(),
        histograms: Vec::new(),
      }),
    }
  }

  /// Searches every metric under a lock, slow with many metrics. Register once and keep
  /// the handle, never per event.
  ///
  /// Panics if the name and labels are registered with another type, unit or `per`.
  pub fn counter(&self, name: &str, unit: Unit, labels: &[(&str, &str)], per: Per) -> Arc<Counter> {
    let mut state = self.state.lock().unwrap();
    let found = state.counters.iter().find(|c| c.is(name, labels)).cloned();
    match found {
      Some(counter) if counter.unit() == unit && counter.per() == per => counter,
      Some(_) => mismatch(name),
      None if state.has(name, labels) => mismatch(name),
      None => {
        let counter = Arc::new(Counter::new(name, unit, per, labels));
        state.counters.push(counter.clone());
        counter
      }
    }
  }

  /// Searches every metric under a lock, slow with many metrics. Register once and keep
  /// the handle, never per event.
  ///
  /// Panics if the name and labels are registered with another type or unit.
  pub fn gauge(&self, name: &str, unit: Unit, labels: &[(&str, &str)]) -> Arc<Gauge> {
    let mut state = self.state.lock().unwrap();
    state.add(|s| &mut s.gauges, name, unit, labels)
  }

  /// Searches every metric under a lock, slow with many metrics. Register once and keep
  /// the handle, never per event.
  ///
  /// Panics if the name and labels are registered with another type or unit.
  pub fn histogram(&self, name: &str, unit: Unit, labels: &[(&str, &str)]) -> Arc<Histogram> {
    let mut state = self.state.lock().unwrap();
    state.add(|s| &mut s.histograms, name, unit, labels)
  }

  /// Fills `snapshot` with every metric and its value over the current interval. A
  /// snapshot this registry filled before only gets new values and the metrics
  /// registered since.
  pub fn write_to(&self, snapshot: &mut Snapshot) {
    let state = self.state.lock().unwrap();
    if snapshot.registry != self.id {
      *snapshot = Snapshot {
        registry: self.id,
        ..Snapshot::default()
      };
    }
    let seconds = ((self.clock)() - state.interval_start).as_secs_f64();
    write_counters(&state.counters, &mut snapshot.counters, seconds);
    write(&state.gauges, &mut snapshot.gauges);
    write(&state.histograms, &mut snapshot.histograms);
  }

  /// Ends the current interval and starts the next one.
  pub fn start_interval(&self) {
    let mut state = self.state.lock().unwrap();
    state.interval_start = (self.clock)();
    for counter in &state.counters {
      counter.start_interval();
    }
    for histogram in &state.histograms {
      histogram.start_interval();
    }
  }
}

impl State {
  /// The metric of the list `pick` gives, added if no metric has the name and labels.
  fn add<T: Metric>(
    &mut self,
    pick: fn(&mut State) -> &mut Vec<Arc<T>>,
    name: &str,
    unit: Unit,
    labels: &[(&str, &str)],
  ) -> Arc<T> {
    let found = pick(self).iter().find(|m| m.is(name, labels)).cloned();
    match found {
      Some(metric) if metric.unit() == unit => metric,
      Some(_) => mismatch(name),
      None if self.has(name, labels) => mismatch(name),
      None => {
        let metric = Arc::new(T::new(name, unit, labels));
        pick(self).push(metric.clone());
        metric
      }
    }
  }

  fn has(&self, name: &str, labels: &[(&str, &str)]) -> bool {
    self.counters.iter().any(|m| m.is(name, labels))
      || self.gauges.iter().any(|m| m.is(name, labels))
      || self.histograms.iter().any(|m| m.is(name, labels))
  }
}

/// Writes the values of `metrics` into `entries`, adding an entry for each metric
/// registered since.
fn write<T: Metric>(metrics: &[Arc<T>], entries: &mut Vec<Entry<T::Value>>) {
  for (i, metric) in metrics.iter().enumerate() {
    let value = metric.value();
    match entries.get_mut(i) {
      Some(entry) => entry.value = value,
      None => entries.push(Entry {
        name: metric.name().to_string(),
        labels: metric.labels().clone(),
        value,
      }),
    }
  }
}

/// Writes the values of `counters` over an interval of `seconds` into `entries`, adding an
/// entry for each counter registered since.
fn write_counters(
  counters: &[Arc<Counter>],
  entries: &mut Vec<Entry<counter::Value>>,
  seconds: f64,
) {
  for (i, counter) in counters.iter().enumerate() {
    let value = counter.value(seconds);
    match entries.get_mut(i) {
      Some(entry) => entry.value = value,
      None => entries.push(Entry {
        name: counter.name().to_string(),
        labels: counter.labels().clone(),
        value,
      }),
    }
  }
}

fn mismatch(name: &str) -> ! {
  panic!("metric {name} is already registered with another type, unit or per")
}

#[cfg(test)]
mod tests {
  use std::panic::{AssertUnwindSafe, catch_unwind};
  use std::sync::Arc;

  use super::{Entry, Labels, Per, Registry, Snapshot, Unit, gauge, registry};

  #[test]
  fn registered_again() {
    let registry = Registry::new();
    let first = registry.counter(
      "gw_messages",
      Unit::None,
      &[("venue", "okx"), ("conn", "1")],
      Per::None,
    );
    let again = registry.counter(
      "gw_messages",
      Unit::None,
      &[("venue", "okx"), ("conn", "1")],
      Per::None,
    );
    let reordered = registry.counter(
      "gw_messages",
      Unit::None,
      &[("conn", "1"), ("venue", "okx")],
      Per::None,
    );
    let other = registry.counter(
      "gw_messages",
      Unit::None,
      &[("venue", "binance")],
      Per::None,
    );
    first.add(1);
    again.add(2);
    reordered.add(4);
    other.add(5);

    let mut snapshot = Snapshot::default();
    registry.write_to(&mut snapshot);
    let mut totals: Vec<u64> = snapshot.counters().iter().map(|c| c.value.total).collect();
    totals.sort();
    assert!(Arc::ptr_eq(&first, &again), "registered again is the same");
    assert_eq!(
      totals,
      [3, 4, 5],
      "same name and labels in the same order is one metric, in another order another one"
    );
  }

  #[test]
  fn mismatch() {
    let registry = Registry::new();
    registry.counter("gw_messages", Unit::None, &[], Per::None);
    registry.gauge("gw_queue_depth", Unit::None, &[]);
    let check = |name: &str, register: &dyn Fn()| {
      let result = catch_unwind(AssertUnwindSafe(register));
      assert!(result.is_err(), "{name}");
    };
    check("gauge over a counter", &|| {
      registry.gauge("gw_messages", Unit::None, &[]);
    });
    check("histogram over a counter", &|| {
      registry.histogram("gw_messages", Unit::None, &[]);
    });
    check("counter over a gauge", &|| {
      registry.counter("gw_queue_depth", Unit::None, &[], Per::None);
    });
    check("another unit", &|| {
      registry.counter("gw_messages", Unit::Ns, &[], Per::None);
    });
    check("another per", &|| {
      registry.counter("gw_messages", Unit::None, &[], Per::Second);
    });
  }

  #[test]
  fn process() {
    assert!(std::ptr::eq(registry(), registry()));
  }

  #[test]
  fn write_to() {
    let gauge = |name: &str, labels: &[(&str, &str)], unit, value| Entry {
      name: name.to_string(),
      labels: Labels::new(labels),
      value: gauge::Value { unit, value },
    };
    let registry = Registry::new();
    let labels = [("host", "a"), ("core", "0")];
    registry
      .gauge("sys_cpu_total_pct", Unit::Pct, &labels)
      .set(34.0);
    let mut snapshot = Snapshot::default();
    registry.write_to(&mut snapshot);
    assert_eq!(
      snapshot.gauges(),
      [gauge("sys_cpu_total_pct", &labels, Unit::Pct, 34.0)]
    );
    assert!(snapshot.counters().is_empty() && snapshot.histograms().is_empty());

    registry
      .gauge("sys_cpu_total_pct", Unit::Pct, &labels)
      .set(50.0);
    registry
      .counter("gw_messages", Unit::None, &[], Per::None)
      .add(7);
    registry.write_to(&mut snapshot);
    assert_eq!(
      snapshot.gauges(),
      [gauge("sys_cpu_total_pct", &labels, Unit::Pct, 50.0)],
      "new values"
    );
    assert_eq!(
      (
        snapshot.counters()[0].name.as_str(),
        snapshot.counters()[0].value.total
      ),
      ("gw_messages", 7),
      "a metric registered since"
    );

    let other = Registry::new();
    other
      .gauge("sys_ram_used_mb", Unit::Mb, &[("host", "b")])
      .set(12000.0);
    other.write_to(&mut snapshot);
    assert_eq!(
      snapshot.gauges(),
      [gauge(
        "sys_ram_used_mb",
        &[("host", "b")],
        Unit::Mb,
        12000.0
      )],
      "filled by another registry"
    );
    assert!(snapshot.counters().is_empty(), "filled by another registry");
  }

  #[test]
  fn threads() {
    let registry = Registry::new();
    let latency = registry.histogram("gw_wakeup_to_publish_ns", Unit::Ns, &[]);
    std::thread::scope(|scope| {
      for t in 0..4 {
        let latency = latency.clone();
        scope.spawn(move || {
          for v in 0..10_000 {
            latency.record(t * 10_000 + v);
          }
        });
      }
    });

    let mut snapshot = Snapshot::default();
    registry.write_to(&mut snapshot);
    let histogram = &snapshot.histograms()[0].value;
    assert_eq!((histogram.count, histogram.max), (40_000, 39_999));
  }
}
