use std::collections::HashSet;
use std::ffi::OsStr;
use std::sync::Arc;

use sysinfo::{
  Component, Components, Disks, Networks, Pid, ProcessRefreshKind, ProcessesToUpdate, System,
};

use crate::{Counter, Gauge, Per, Registry, Unit};

const BYTES_PER_MB: f64 = 1_000_000.0;

struct TempSensor {
  components: Components,
  index: usize,
}

impl TempSensor {
  /// Fails when no sensor has the name, the error lists those there are.
  fn find(name: &str) -> Result<Self, Error> {
    let components = Components::new_with_refreshed_list()?;
    let mut labels: Vec<String> = components.iter().map(Self::label).collect();
    if let Some(index) = labels.iter().position(|label| label == name) {
      return Ok(Self { components, index });
    }
    labels.sort();
    Err(Error::UnknownSensor {
      name: name.to_string(),
      known: labels,
    })
  }

  fn refresh(&mut self) {
    self.components[self.index].refresh();
  }

  /// Degrees Celsius at the last refresh, `None` when the sensor could not be read.
  fn temperature(&self) -> Option<f32> {
    self.components[self.index].temperature()
  }

  /// Linux thermal zones without a label are named by their type.
  fn label(component: &Component) -> String {
    // sysinfo leaves thermal zones unlabeled.
    #[cfg(target_os = "linux")]
    if component.label().is_empty()
      && let Some(zone) = component.id()
      && let Ok(kind) = std::fs::read_to_string(format!("/sys/class/thermal/{zone}/type"))
    {
      return kind.trim_end().to_string();
    }
    component.label().to_string()
  }
}

/// Figures of the machine and this process, read from the operating system.
pub struct Host {
  system: System,
  pid: Pid,
  disks: Disks,
  networks: Networks,
  temp_sensor: Option<TempSensor>,
  interface: String,

  cpu_total: Arc<Gauge>,
  cpu_process: Arc<Gauge>,
  cpu_temp: Option<Arc<Gauge>>,
  ram_total: Arc<Gauge>,
  ram_used: Arc<Gauge>,
  ram_process: Arc<Gauge>,
  disk_read: Arc<Counter>,
  disk_written: Arc<Counter>,
  net_rx: Arc<Counter>,
  net_tx: Arc<Counter>,
}

#[derive(Debug, thiserror::Error)]
pub enum Error {
  #[error("no sensor {name:?}, there are: {}", known.join(", "))]
  UnknownSensor { name: String, known: Vec<String> },

  #[error("no network interface {name:?}, there are: {}", known.join(", "))]
  UnknownInterface { name: String, known: Vec<String> },

  #[error("cannot read the system: {0}")]
  System(#[from] sysinfo::Error),
}

impl Host {
  /// Registers the host metrics in `registry`, without the temperature when `sensor`
  /// is `None` or empty. Fails when the sensor or the interface is not on this machine,
  /// or when the system cannot be read.
  pub fn new(registry: &Registry, sensor: Option<&str>, interface: &str) -> Result<Self, Error> {
    let sensor = match sensor.filter(|name| !name.is_empty()) {
      Some(name) => Some(TempSensor::find(name)?),
      None => None,
    };
    let networks = Networks::new_with_refreshed_list()?;
    if !networks.contains_key(OsStr::new(interface)) {
      let mut known: Vec<String> = networks
        .keys()
        .map(|name| name.to_string_lossy().into_owned())
        .collect();
      known.sort();
      return Err(Error::UnknownInterface {
        name: interface.to_string(),
        known,
      });
    }

    let mut system = System::new()?;
    system.refresh_cpu_usage();
    let gauge = |name, unit| registry.gauge(name, unit, &[]);
    let counter = |name| registry.counter(name, Unit::Bytes, &[], Per::Second);
    let mut host = Self {
      system,
      pid: Pid::from_u32(std::process::id()),
      disks: Disks::new_with_refreshed_list()?,
      networks,
      interface: interface.to_string(),
      cpu_total: gauge("sys_cpu_total_pct", Unit::Pct),
      cpu_process: gauge("sys_cpu_process_pct", Unit::Pct),
      cpu_temp: sensor.is_some().then(|| gauge("sys_cpu_temp_c", Unit::C)),
      ram_total: gauge("sys_ram_total_mb", Unit::Mb),
      ram_used: gauge("sys_ram_used_mb", Unit::Mb),
      ram_process: gauge("sys_ram_process_mb", Unit::Mb),
      disk_read: counter("sys_disk_read_bytes"),
      disk_written: counter("sys_disk_written_bytes"),
      net_rx: counter("sys_net_rx_bytes"),
      net_tx: counter("sys_net_tx_bytes"),
      temp_sensor: sensor,
    };
    host.refresh_process();
    Ok(host)
  }

  /// Sets the gauges and adds to the counters. Usage is the average since the previous
  /// call, or since `new`. Blocks on system calls, keep it off latency-sensitive threads.
  pub fn sample(&mut self) {
    self.system.refresh_cpu_usage();
    self.system.refresh_memory();
    self.refresh_process();
    let cores = self.system.cpus().len().max(1) as f64;
    self
      .cpu_total
      .set(f64::from(self.system.global_cpu_usage()));
    if let Some(process) = self.system.process(self.pid) {
      self.cpu_process.set(f64::from(process.cpu_usage()) / cores);
      self.ram_process.set(process.memory() as f64 / BYTES_PER_MB);
    }
    self
      .ram_total
      .set(self.system.total_memory() as f64 / BYTES_PER_MB);
    self
      .ram_used
      .set(self.system.used_memory() as f64 / BYTES_PER_MB);

    if let (Some(gauge), Some(sensor)) = (&self.cpu_temp, &mut self.temp_sensor) {
      sensor.refresh();
      if let Some(temperature) = sensor.temperature() {
        gauge.set(f64::from(temperature));
      }
    }

    // One disk can be listed once per volume with the same counters, count it once.
    self.disks.refresh(false);
    let mut seen = HashSet::new();
    let (mut read, mut written) = (0, 0);
    for disk in self.disks.iter() {
      if seen.insert(disk.name().to_owned()) {
        read += disk.usage().read_bytes;
        written += disk.usage().written_bytes;
      }
    }
    self.disk_read.add(read);
    self.disk_written.add(written);

    self.networks.refresh(false);
    if let Some(network) = self.networks.get(OsStr::new(&self.interface)) {
      self.net_rx.add(network.received());
      self.net_tx.add(network.transmitted());
    }
  }

  fn refresh_process(&mut self) {
    self.system.refresh_processes_specifics(
      ProcessesToUpdate::Some(&[self.pid]),
      true,
      ProcessRefreshKind::nothing().with_cpu().with_memory(),
    );
  }
}

#[cfg(test)]
mod tests {
  use sysinfo::{Components, Networks};

  use std::collections::BTreeMap;

  use super::{Error, Host};
  use crate::{Registry, Snapshot, Unit};

  /// The gauges by name.
  fn gauges(registry: &Registry) -> BTreeMap<String, f64> {
    let mut snapshot = Snapshot::default();
    registry.write_to(&mut snapshot);
    snapshot
      .gauges()
      .iter()
      .map(|g| (g.name.clone(), g.value.value))
      .collect()
  }

  fn any_interface() -> String {
    Networks::new_with_refreshed_list()
      .unwrap()
      .keys()
      .next()
      .expect("a network interface")
      .to_string_lossy()
      .into_owned()
  }

  #[test]
  fn sample() {
    let sensor = Components::new_with_refreshed_list()
      .unwrap()
      .iter()
      .find(|c| c.temperature().is_some_and(|t| t > 0.0))
      .map(|c| c.label().to_string())
      .filter(|label| !label.is_empty());
    let registry = Registry::new();
    let mut host = Host::new(&registry, sensor.as_deref(), &any_interface()).unwrap();
    let busy = std::time::Instant::now();
    while busy.elapsed().as_millis() < 300 {
      std::hint::black_box(busy.elapsed());
    }
    host.sample();

    let mut snapshot = Snapshot::default();
    registry.write_to(&mut snapshot);
    for gauge in snapshot.gauges() {
      let (name, value) = (&gauge.name, gauge.value.value);
      let in_range = match gauge.value.unit {
        Unit::Pct => (0.0..=100.0).contains(&value),
        Unit::C => (0.0..=150.0).contains(&value),
        Unit::Mb => value >= 0.0,
        Unit::None | Unit::Ns | Unit::Bytes => false,
      };
      assert!(in_range, "{name} = {value}");
    }
    let gauges = gauges(&registry);
    let ram = |name| gauges[name];
    assert!(ram("sys_ram_used_mb") > 0.0, "used RAM is measured");
    assert!(ram("sys_ram_process_mb") > 0.0, "process RAM is measured");
    assert!(
      ram("sys_ram_used_mb") <= ram("sys_ram_total_mb"),
      "used RAM fits"
    );
  }

  #[test]
  fn empty_sensor() {
    let registry = Registry::new();
    Host::new(&registry, Some(""), &any_interface()).unwrap();
    assert!(!gauges(&registry).contains_key("sys_cpu_temp_c"));
  }

  #[test]
  fn unknown() {
    let registry = Registry::new();
    let interface = any_interface();
    let cases = [
      (
        "unknown sensor",
        Some("no such sensor"),
        interface.as_str(),
        "sensor",
      ),
      ("unknown interface", None, "no-such-if", "interface"),
    ];
    for (name, sensor, interface, expected) in cases {
      let error = Host::new(&registry, sensor, interface).err();
      let actual = match error {
        Some(Error::UnknownSensor { .. }) => "sensor",
        Some(Error::UnknownInterface { .. }) => "interface",
        Some(Error::System(error)) => panic!("{name}: {error}"),
        None => "none",
      };
      assert_eq!(actual, expected, "{name}");
    }
  }
}
