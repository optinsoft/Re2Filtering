#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <queue>
#include <string>
#include <vector>

#include "absl/strings/string_view.h"

namespace detail {

    constexpr std::array<unsigned char, 256> MakeAsciiLowerTable() {
        std::array<unsigned char, 256> table{};
        for (size_t i = 0; i < 256; ++i) {
            table[i] = (i >= 'A' && i <= 'Z')
                ? static_cast<unsigned char>(i + ('a' - 'A'))
                : static_cast<unsigned char>(i);
        }
        return table;
    }

    inline constexpr std::array<unsigned char, 256> kAsciiLower =
        MakeAsciiLowerTable();

}  // namespace detail

class AhoCorasick {
public:
    void Build(const std::vector<std::string>& atoms) {
        // 1. Build byte-to-equivalence-class map (class 0 = unused bytes).
        // Uppercase ASCII bytes map directly to their lowercase class.
        byte_to_class_.fill(0);
        std::array<uint8_t, 256> lower_to_class{};
        uint16_t next_class = 1;

        for (const std::string& atom : atoms) {
            for (unsigned char raw : atom) {
                unsigned char ch = detail::kAsciiLower[raw];
                if (lower_to_class[ch] == 0 && next_class < 256) {
                    lower_to_class[ch] = static_cast<uint8_t>(next_class++);
                }
            }
        }

        for (size_t b = 0; b < 256; ++b) {
            byte_to_class_[b] = lower_to_class[detail::kAsciiLower[b]];
        }
        alphabet_size_ = next_class;

        unsigned shift = 1;
        while ((size_t{ 1 } << shift) < next_class) {
            ++shift;
        }
        row_shift_ = shift;
        alphabet_size_ = size_t{ 1 } << shift;

        static constexpr uint32_t kNoLink = std::numeric_limits<uint32_t>::max();

        // 2. Build trie over compressed symbol classes.
        struct TrieNode {
            std::vector<uint32_t> next;
            uint32_t fail = 0;
            uint32_t dict_link = kNoLink;
            std::vector<int> outputs;

            explicit TrieNode(size_t alpha) : next(alpha, kNoLink) {}
        };

        std::vector<TrieNode> trie;
        trie.emplace_back(alphabet_size_);  // root = 0

        for (int atom_id = 0; atom_id < static_cast<int>(atoms.size()); ++atom_id) {
            uint32_t state = 0;
            for (unsigned char raw : atoms[atom_id]) {
                uint8_t sym = byte_to_class_[raw];
                uint32_t next_state = trie[state].next[sym];
                if (next_state == kNoLink) {
                    next_state = static_cast<uint32_t>(trie.size());
                    trie[state].next[sym] = next_state;
                    trie.emplace_back(alphabet_size_);
                }
                state = next_state;
            }
            trie[state].outputs.push_back(atom_id);
        }

        // 3. Complete into a total DFA in BFS order.
        std::queue<uint32_t> q;
        for (size_t sym = 0; sym < alphabet_size_; ++sym) {
            uint32_t next_state = trie[0].next[sym];
            if (next_state != kNoLink) {
                trie[next_state].fail = 0;
                q.push(next_state);
            }
            else {
                trie[0].next[sym] = 0;
            }
        }

        while (!q.empty()) {
            uint32_t u = q.front();
            q.pop();

            uint32_t f = trie[u].fail;
            for (size_t sym = 0; sym < alphabet_size_; ++sym) {
                uint32_t v = trie[u].next[sym];
                if (v != kNoLink) {
                    uint32_t vf = trie[f].next[sym];
                    trie[v].fail = vf;
                    trie[v].dict_link =
                        !trie[vf].outputs.empty() ? vf : trie[vf].dict_link;
                    q.push(v);
                }
                else {
                    trie[u].next[sym] = trie[f].next[sym];
                }
            }
        }

        // Renumber the states so that those with outputs come last. The scan then
        // detects a match by comparing the state with first_output_state_,
        // without reading states_ for every byte.
        {
            const size_t n = trie.size();
            auto has_output = [&trie](size_t s) {
                return !trie[s].outputs.empty() || trie[s].dict_link != kNoLink;
                };
            std::vector<uint32_t> id(n);
            uint32_t next_id = 0;
            for (size_t s = 0; s < n; ++s)
                if (!has_output(s)) id[s] = next_id++;
            first_output_state_ = next_id;
            for (size_t s = 0; s < n; ++s)
                if (has_output(s)) id[s] = next_id++;
            start_state_ = id[0];

            std::vector<TrieNode> ordered(n, TrieNode(0));
            for (size_t s = 0; s < n; ++s) {
                TrieNode& node = trie[s];
                for (uint32_t& t : node.next) t = id[t];
                if (node.dict_link != kNoLink) node.dict_link = id[node.dict_link];
                ordered[id[s]] = std::move(node);
            }
            trie.swap(ordered);
        }

        // 4. Pack transitions into uint16_t when possible, else uint32_t.
        const size_t state_count = trie.size();
        const size_t total_entries = state_count * alphabet_size_;
        use_u16_ = (state_count <= std::numeric_limits<uint16_t>::max());

        if (use_u16_) {
            transitions_u32_.clear();
            transitions_u32_.shrink_to_fit();
            transitions_u16_.resize(total_entries);
        }
        else {
            transitions_u16_.clear();
            transitions_u16_.shrink_to_fit();
            transitions_u32_.resize(total_entries);
        }

        states_.resize(state_count);
        outputs_.clear();

        for (size_t s = 0; s < state_count; ++s) {
            const auto& src = trie[s].next;
            const size_t row = s * alphabet_size_;
            if (use_u16_) {
                for (size_t sym = 0; sym < alphabet_size_; ++sym) {
                    transitions_u16_[row + sym] = static_cast<uint16_t>(src[sym]);
                }
            }
            else {
                for (size_t sym = 0; sym < alphabet_size_; ++sym) {
                    transitions_u32_[row + sym] = src[sym];
                }
            }

            uint32_t offset = static_cast<uint32_t>(outputs_.size());
            for (uint32_t out_state = static_cast<uint32_t>(s); out_state != kNoLink;
                out_state = trie[out_state].dict_link) {
                for (int atom_id : trie[out_state].outputs) {
                    outputs_.push_back(atom_id);
                }
            }
            uint32_t count = static_cast<uint32_t>(outputs_.size()) - offset;
            states_[s] = StateOutputs{ offset, count };
        }
    }

    void FindMatchedAtoms(absl::string_view text,
        size_t atom_count,
        std::vector<int>* matched) const {
        matched->clear();
        if (atom_count == 0 || alphabet_size_ <= 1) {
            return;
        }

        thread_local std::vector<uint32_t> seen_gen;
        thread_local uint32_t current_gen = 0;

        if (seen_gen.size() < atom_count) {
            seen_gen.resize(atom_count, 0);
        }
        if (++current_gen == 0) {
            std::fill(seen_gen.begin(), seen_gen.end(), 0);
            current_gen = 1;
        }

        if (use_u16_) {
            ScanImpl(transitions_u16_.data(), text, seen_gen.data(), current_gen,
                matched);
        }
        else {
            ScanImpl(transitions_u32_.data(), text, seen_gen.data(), current_gen,
                matched);
        }
    }

private:
    struct StateOutputs {
        uint32_t offset = 0;
        uint32_t count = 0;
    };

    template <typename StateIndex>
    void ScanImpl(const StateIndex* const trans,
        absl::string_view text,
        uint32_t* const seen,
        const uint32_t gen,
        std::vector<int>* matched) const {
        const uint8_t* const b2c = byte_to_class_.data();
        const StateOutputs* const state_outs = states_.data();
        const int* const outs = outputs_.data();
        const unsigned shift = row_shift_;

        size_t state = start_state_;
        const size_t first_output = first_output_state_;
        const auto* ptr = reinterpret_cast<const unsigned char*>(text.data());
        const auto* end = ptr + text.size();

        while (ptr < end) {
            uint8_t sym = b2c[*ptr++];
            state = trans[(state << shift) | sym];

            if (state >= first_output) {
                const StateOutputs info = state_outs[state];
                const uint32_t stop = info.offset + info.count;
                for (uint32_t i = info.offset; i < stop; ++i) {
                    int atom_id = outs[i];
                    if (seen[atom_id] != gen) {
                        seen[atom_id] = gen;
                        matched->push_back(atom_id);
                    }
                }
            }
        }
    }

    std::array<uint8_t, 256> byte_to_class_{};
    size_t alphabet_size_ = 2;
    unsigned row_shift_ = 1;
    bool use_u16_ = true;
    uint32_t start_state_ = 0;
    uint32_t first_output_state_ = 0;
    std::vector<uint16_t> transitions_u16_;
    std::vector<uint32_t> transitions_u32_;
    std::vector<StateOutputs> states_;
    std::vector<int> outputs_;
};