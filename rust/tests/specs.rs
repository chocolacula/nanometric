use std::sync::Arc;
use std::sync::atomic::{AtomicU64, Ordering::Relaxed};
use std::time::Duration;

use nanometric::{Host, Labels, Per, Registry, Snapshot, Unit};
use serde_json::Value;

fn unit(name: &str) -> Unit {
  match name {
    "none" => Unit::None,
    "ns" => Unit::Ns,
    "mb" => Unit::Mb,
    "bytes" => Unit::Bytes,
    "pct" => Unit::Pct,
    "c" => Unit::C,
    _ => panic!("unknown unit {name}"),
  }
}

/// One metric as text.
#[derive(Debug, PartialEq, Eq, PartialOrd, Ord)]
struct Row {
  name: String,
  labels: String,
  value: String,
}

/// Every metric as text, sorted.
fn rows(registry: &Registry) -> Vec<Row> {
  let mut snapshot = Snapshot::default();
  registry.write_to(&mut snapshot);
  let row = |name: &str, labels: &Labels, value: String| Row {
    name: name.to_string(),
    labels: labels.format(),
    value,
  };
  let mut result: Vec<Row> = snapshot
    .counters()
    .iter()
    .map(|e| row(&e.name, &e.labels, e.value.format()))
    .chain(
      snapshot
        .gauges()
        .iter()
        .map(|e| row(&e.name, &e.labels, e.value.format())),
    )
    .chain(
      snapshot
        .histograms()
        .iter()
        .map(|e| row(&e.name, &e.labels, e.value.format())),
    )
    .collect();
  result.sort();
  result
}

fn text(value: &Value) -> String {
  value.as_str().unwrap().to_string()
}

fn per(name: Option<&str>) -> Per {
  match name {
    None => Per::None,
    Some("second") => Per::Second,
    Some("minute") => Per::Minute,
    Some(other) => panic!("unknown per {other}"),
  }
}

/// Applies one operation of a scenario to the registry.
fn apply(registry: &Registry, op: &Value) {
  let labels: Vec<(&str, &str)> = op["labels"]
    .as_object()
    .unwrap()
    .iter()
    .map(|(k, v)| (k.as_str(), v.as_str().unwrap()))
    .collect();
  let unit = unit(op["unit"].as_str().unwrap());
  if let Some(name) = op["counter"].as_str() {
    registry
      .counter(name, unit, &labels, per(op["per"].as_str()))
      .add(op["add"].as_u64().unwrap());
  } else if let Some(name) = op["gauge"].as_str() {
    registry
      .gauge(name, unit, &labels)
      .set(op["set"].as_f64().unwrap());
  } else if let Some(name) = op["histogram"].as_str() {
    let histogram = registry.histogram(name, unit, &labels);
    for value in op["record"].as_array().unwrap() {
      histogram.record(value.as_u64().unwrap());
    }
  } else {
    panic!("unknown operation {op}");
  }
}

#[test]
fn specs() {
  let path = concat!(env!("CARGO_MANIFEST_DIR"), "/../test/specs.json");
  let specs: Value = serde_json::from_str(&std::fs::read_to_string(path).unwrap()).unwrap();
  let interval_ms = specs["interval_s"].as_u64().unwrap() * 1000;

  for scenario in specs["scenarios"].as_array().unwrap() {
    let name = scenario["name"].as_str().unwrap();
    let now_ms = Arc::new(AtomicU64::new(0));
    let clock = now_ms.clone();
    let registry = Registry::with_clock(move || Duration::from_millis(clock.load(Relaxed)));

    for (i, step) in scenario["steps"].as_array().unwrap().iter().enumerate() {
      if i > 0 {
        registry.start_interval();
      }
      for op in step.as_array().unwrap() {
        apply(&registry, op);
      }
      now_ms.fetch_add(interval_ms, Relaxed);
    }

    let mut expected: Vec<Row> = scenario["expected"]
      .as_array()
      .unwrap()
      .iter()
      .map(|r| Row {
        name: text(&r["name"]),
        labels: text(&r["labels"]),
        value: text(&r["value"]),
      })
      .collect();
    expected.sort();
    assert_eq!(rows(&registry), expected, "{name}");
  }
}

#[test]
fn host() {
  let path = concat!(env!("CARGO_MANIFEST_DIR"), "/../test/specs.json");
  let specs: Value = serde_json::from_str(&std::fs::read_to_string(path).unwrap()).unwrap();
  let sensor = sysinfo::Components::new_with_refreshed_list()
    .unwrap()
    .iter()
    .next()
    .map(|c| c.label().to_string())
    .filter(|label| !label.is_empty());
  let interface = sysinfo::Networks::new_with_refreshed_list()
    .unwrap()
    .keys()
    .next()
    .unwrap()
    .to_string_lossy()
    .into_owned();
  let registry = Registry::new();
  Host::new(&registry, sensor.as_deref(), &interface).unwrap();

  let actual: Vec<String> = rows(&registry).into_iter().map(|r| r.name).collect();
  let mut expected: Vec<String> = specs["host"]
    .as_array()
    .unwrap()
    .iter()
    .map(text)
    .filter(|name| sensor.is_some() || name != "sys_cpu_temp_c")
    .collect();
  expected.sort();
  assert_eq!(
    actual, expected,
    "a machine without sensors has no temperature"
  );
}
