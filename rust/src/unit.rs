use std::fmt::Write;

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum Unit {
  #[default]
  None,
  Ns,
  Mb,
  Bytes,
  Pct,
  C,
}

impl Unit {
  /// Each name is 1000 times the previous one. A leading space separates a named unit.
  fn names(self) -> &'static [&'static str] {
    match self {
      Unit::None => &["", "k", "M", "G"],
      Unit::Ns => &[" ns", " µs", " ms", " s"],
      Unit::Mb => &[" MB", " GB", " TB"],
      Unit::Bytes => &[" B", " kB", " MB", " GB", " TB"],
      Unit::Pct => &[" %"],
      Unit::C => &[" °C"],
    }
  }

  /// Appends `x` scaled and rounded, followed by the name of its scale.
  pub(crate) fn format_to(self, x: f64, text: &mut String) {
    let names = self.names();
    let mut x = x;
    let mut scale = 0;
    while scale + 1 < names.len() && x.abs() >= 1000.0 {
      x /= 1000.0;
      scale += 1;
    }

    // 3 significant digits without trailing zeros, no decimals from 100, ties to even.
    if x == 0.0 {
      text.push('0');
    } else {
      let digits = x.abs().log10().floor() as i32;
      let decimals = (2 - digits).max(0) as usize;
      let start = text.len();
      write!(text, "{x:.decimals$}").unwrap();
      if text[start..].contains('.') {
        let kept = text[start..]
          .trim_end_matches('0')
          .trim_end_matches('.')
          .len();
        text.truncate(start + kept);
      }
    }
    text.push_str(names[scale]);
  }
}

#[cfg(test)]
mod tests {
  use scoped_trace::scoped_trace;

  use super::Unit;

  #[test]
  fn numbers() {
    let check = |name: &str, x: f64, unit: Unit, expected: &str| {
      scoped_trace!("{name}");
      let mut actual = String::new();
      unit.format_to(x, &mut actual);
      assert_eq!(actual, expected);
    };
    check("zero", 0.0, Unit::None, "0");
    check("small", 0.000123, Unit::None, "0.000123");
    check("rounds up a digit", 9.996, Unit::None, "10");
    check("hundreds", 123.4, Unit::None, "123");
    check("below the next unit", 999.4, Unit::None, "999");
    check("rounds to 1000 before scaling", 999.6, Unit::None, "1000");
    check("next unit", 1000.0, Unit::None, "1k");
    check("past the last unit", 5e12, Unit::Ns, "5000 s");
    check("single unit", 1500.0, Unit::Pct, "1500 %");
    check("negative", -2150.4, Unit::Mb, "-2.15 GB");
  }
}
