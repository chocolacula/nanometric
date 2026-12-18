use crate::{Labels, counter, gauge, histogram};

#[derive(Clone, Debug, Default, PartialEq)]
pub struct Entry<V> {
  pub name: String,
  pub labels: Labels,
  pub value: V,
}

/// The metrics of a registry, each kind in no specified order.
#[derive(Default)]
pub struct Snapshot {
  /// The id of the registry that filled it, zero for none.
  pub(crate) registry: u64,
  pub(crate) counters: Vec<Entry<counter::Value>>,
  pub(crate) gauges: Vec<Entry<gauge::Value>>,
  pub(crate) histograms: Vec<Entry<histogram::Value>>,
}

impl Snapshot {
  pub fn counters(&self) -> &[Entry<counter::Value>] {
    &self.counters
  }

  pub fn gauges(&self) -> &[Entry<gauge::Value>] {
    &self.gauges
  }

  pub fn histograms(&self) -> &[Entry<histogram::Value>] {
    &self.histograms
  }
}
