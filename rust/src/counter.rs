use std::sync::atomic::{AtomicU64, Ordering::Relaxed};

use crate::{Labels, Padded, Unit};

/// The time a counter's rate is counted per, none for a counter without a rate.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum Per {
  #[default]
  None,
  Second,
  Minute,
}

#[derive(Clone, Debug, Default, PartialEq)]
pub struct Value {
  pub unit: Unit,
  pub per: Per,

  /// Since start.
  pub total: u64,

  /// Added per `per` over the interval, zero without `per`.
  pub rate: f64,
}

impl Value {
  pub fn format_to(&self, text: &mut String) {
    self.unit.format_to(self.total as f64, text);
    let suffix = match self.per {
      Per::None => return,
      Per::Second => "/s",
      Per::Minute => "/min",
    };
    text.push_str(" · ");
    self.unit.format_to(self.rate, text);
    text.push_str(suffix);
  }

  pub fn format(&self) -> String {
    let mut text = String::new();
    self.format_to(&mut text);
    text
  }
}

/// An unsigned total that only grows.
pub struct Counter {
  name: String,
  labels: Labels,
  unit: Unit,
  per: Per,
  total: Padded<AtomicU64>,
  at_interval_start: AtomicU64,
}

impl Counter {
  pub(crate) fn new(name: &str, unit: Unit, per: Per, labels: &[(&str, &str)]) -> Self {
    Self {
      name: name.to_string(),
      labels: Labels::new(labels),
      unit,
      per,
      total: Padded::default(),
      at_interval_start: AtomicU64::new(0),
    }
  }

  pub fn add(&self, n: u64) {
    self.total.fetch_add(n, Relaxed);
  }

  pub(crate) fn name(&self) -> &str {
    &self.name
  }

  pub(crate) fn labels(&self) -> &Labels {
    &self.labels
  }

  pub(crate) fn is(&self, name: &str, labels: &[(&str, &str)]) -> bool {
    self.name == name && self.labels.is(labels)
  }

  pub(crate) fn unit(&self) -> Unit {
    self.unit
  }

  pub(crate) fn per(&self) -> Per {
    self.per
  }

  pub(crate) fn start_interval(&self) {
    self
      .at_interval_start
      .store(self.total.load(Relaxed), Relaxed);
  }

  pub(crate) fn value(&self, seconds: f64) -> Value {
    let total = self.total.load(Relaxed);
    let per_seconds = match self.per {
      Per::None => 0.0,
      Per::Second => 1.0,
      Per::Minute => 60.0,
    };
    let rate = if seconds > 0.0 {
      (total - self.at_interval_start.load(Relaxed)) as f64 / seconds * per_seconds
    } else {
      0.0
    };
    Value {
      unit: self.unit,
      per: self.per,
      total,
      rate,
    }
  }
}
