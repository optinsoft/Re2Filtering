#pragma once

#include <cctype>
#include <cstddef>
#include <cstdint>
#include <queue>
#include <string>
#include <unordered_map>
#include <vector>

#include "absl/strings/string_view.h"

class AhoCorasick {
 public:
  void Build(const std::vector<std::string>& atoms) {
    nodes_.clear();
    nodes_.emplace_back();  // root = 0

    for (int atom_id = 0; atom_id < static_cast<int>(atoms.size()); ++atom_id) {
      int state = 0;
      for (unsigned char ch : atoms[atom_id]) {
        auto [it, inserted] =
            nodes_[state].next.emplace(ch, static_cast<int>(nodes_.size()));
        if (inserted) {
          nodes_.emplace_back();
        }
        state = it->second;
      }
      // Store a list of atom IDs at terminal nodes in case of duplicates.
      nodes_[state].outputs.push_back(atom_id);
    }

    // BFS: build failure links (fail) and dictionary suffix links (dict_link).
    std::queue<int> q;
    for (const auto& [ch, next_state] : nodes_[0].next) {
      nodes_[next_state].fail = 0;
      q.push(next_state);
    }

    while (!q.empty()) {
      int u = q.front();
      q.pop();

      for (const auto& [ch, v] : nodes_[u].next) {
        int f = nodes_[u].fail;
        while (f != 0 && nodes_[f].next.find(ch) == nodes_[f].next.end()) {
          f = nodes_[f].fail;
        }
        auto it = nodes_[f].next.find(ch);
        nodes_[v].fail = (it != nodes_[f].next.end()) ? it->second : 0;

        int vf = nodes_[v].fail;
        nodes_[v].dict_link =
            !nodes_[vf].outputs.empty() ? vf : nodes_[vf].dict_link;

        q.push(v);
      }
    }
  }

  std::vector<int> FindMatchedAtoms(absl::string_view text,
                                    size_t atom_count) const {
    std::vector<uint8_t> seen(atom_count, 0);
    std::vector<int> matched;

    int state = 0;
    for (unsigned char raw : text) {
      // FilteredRE2 outputs atoms in ASCII lowercase.
      unsigned char ch = static_cast<unsigned char>(std::tolower(raw));

      while (state != 0 &&
             nodes_[state].next.find(ch) == nodes_[state].next.end()) {
        state = nodes_[state].fail;
      }
      auto it = nodes_[state].next.find(ch);
      if (it != nodes_[state].next.end()) {
        state = it->second;
      }

      for (int out_state = state; out_state != -1;
           out_state = nodes_[out_state].dict_link) {
        for (int atom_id : nodes_[out_state].outputs) {
          if (!seen[atom_id]) {
            seen[atom_id] = 1;
            matched.push_back(atom_id);
          }
        }
      }
    }

    return matched;
  }

 private:
  struct Node {
    std::unordered_map<unsigned char, int> next;
    int fail = 0;
    int dict_link = -1;
    std::vector<int> outputs;
  };

  std::vector<Node> nodes_;
};
