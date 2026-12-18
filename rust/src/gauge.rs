use std::sync::atomic::{AtomicU64, Ordering::Relaxed};

use crate::{Labels, Metric, Padded, Unit};

#[derive(Clone, Debug, Default, PartialEq)]
pub struct Value {
  pub unit: Unit,
  pub value: f64,
}

impl Value {
  pub fn format_to(&self, text: &mut String) {
    self.unit.format_to(self.value, text);
  }

  pub fn format(&self) -> String {
    let mut text = String::new();
    self.format_to(&mut text);
    text
  }
}

/// The last value set.
pub struct Gauge {
  name: String,
  labels: Labels,
  unit: Unit,
  value: Padded<AtomicU64>,
}

impl Metric for Gauge {
  type Value = Value;

  fn new(name: &str, unit: Unit, labels: &[(&str, &str)]) -> Self {
    Self {
      name: name.to_string(),
      labels: Labels::new(labels),
      unit,
      value: Padded::default(),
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
    Value {
      unit: self.unit,
      value: f64::from_bits(self.value.load(Relaxed)),
    }
  }
}

impl Gauge {
  pub fn set(&self, value: f64) {
    self.value.store(value.to_bits(), Relaxed);
  }
}
