#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct Label {
  pub key: String,
  pub value: String,
}

/// In the order they were registered.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct Labels(Vec<Label>);

impl Labels {
  pub fn new(labels: &[(&str, &str)]) -> Self {
    Self(
      labels
        .iter()
        .map(|(key, value)| Label {
          key: key.to_string(),
          value: value.to_string(),
        })
        .collect(),
    )
  }

  pub fn iter(&self) -> std::slice::Iter<'_, Label> {
    self.0.iter()
  }

  /// Appends the labels to `text` as `README.md` formats them.
  pub fn format_to(&self, text: &mut String) {
    for (i, label) in self.0.iter().enumerate() {
      if i > 0 {
        text.push(' ');
      }
      text.push_str(&label.key);
      text.push('=');
      text.push_str(&label.value);
    }
  }

  pub fn format(&self) -> String {
    let mut text = String::new();
    self.format_to(&mut text);
    text
  }

  pub(crate) fn is(&self, labels: &[(&str, &str)]) -> bool {
    self.0.len() == labels.len()
      && self
        .0
        .iter()
        .zip(labels)
        .all(|(a, (key, value))| a.key == *key && a.value == *value)
  }
}

impl<'a> IntoIterator for &'a Labels {
  type Item = &'a Label;
  type IntoIter = std::slice::Iter<'a, Label>;

  fn into_iter(self) -> Self::IntoIter {
    self.0.iter()
  }
}

#[cfg(test)]
mod tests {
  use scoped_trace::scoped_trace;

  use super::Labels;

  #[test]
  fn format() {
    let check = |name: &str, labels: &[(&str, &str)], expected: &str| {
      scoped_trace!("{name}");
      assert_eq!(Labels::new(labels).format(), expected);
    };
    check("none", &[], "");
    check("one", &[("venue", "okx")], "venue=okx");
    check(
      "registration order",
      &[("venue", "okx"), ("conn", "1")],
      "venue=okx conn=1",
    );
  }
}
