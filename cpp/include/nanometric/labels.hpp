#pragma once

#include <algorithm>
#include <initializer_list>
#include <span>
#include <string>
#include <vector>

namespace nanometric {

struct Label {
  std::string key;
  std::string value;

  bool operator==(const Label&) const = default;
};

class Labels {
  std::vector<Label> labels_;

 public:
  Labels() = default;

  explicit Labels(std::span<const Label> labels) : labels_(labels.begin(), labels.end()) {
  }

  Labels(std::initializer_list<Label> labels) : labels_(labels) {
  }

  bool operator==(const Labels&) const = default;

  bool operator==(std::span<const Label> labels) const {
    return std::ranges::equal(labels_, labels);
  }

  auto begin() const {
    return labels_.begin();
  }

  auto end() const {
    return labels_.end();
  }

  /// Appends the labels to `text` as `README.md` formats them.
  void format_to(std::string& text) const {
    for (const auto& label : labels_) {
      if (&label != &labels_.front()) {
        text += ' ';
      }
      text += label.key;
      text += '=';
      text += label.value;
    }
  }

  std::string format() const {
    std::string text;
    format_to(text);
    return text;
  }
};

}  // namespace nanometric
