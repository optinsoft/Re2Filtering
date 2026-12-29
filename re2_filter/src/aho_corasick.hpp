#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <queue>
#include <string>
#include <vector>
#include <algorithm>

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
        constexpr size_t kAlphabet = 256;

        struct TrieNode {
            std::array<int, kAlphabet> next;
            int fail = 0;
            int dict_link = -1;
            std::vector<int> outputs;

            TrieNode() { next.fill(-1); }
        };

        std::vector<TrieNode> trie;
        trie.emplace_back();  // root = 0

        for (int atom_id = 0; atom_id < static_cast<int>(atoms.size()); ++atom_id) {
            int state = 0;
            for (unsigned char ch : atoms[atom_id]) {
                int next_state = trie[state].next[ch];
                if (next_state == -1) {
                    next_state = static_cast<int>(trie.size());
                    trie[state].next[ch] = next_state;
                    trie.emplace_back();
                }
                state = next_state;
            }
            trie[state].outputs.push_back(atom_id);
        }

        // Complete the automaton into a total DFA in BFS order.
        std::queue<int> q;
        for (size_t ch = 0; ch < kAlphabet; ++ch) {
            int next_state = trie[0].next[ch];
            if (next_state != -1) {
                trie[next_state].fail = 0;
                q.push(next_state);
            }
            else {
                trie[0].next[ch] = 0;
            }
        }

        while (!q.empty()) {
            int u = q.front();
            q.pop();

            int f = trie[u].fail;
            for (size_t ch = 0; ch < kAlphabet; ++ch) {
                int v = trie[u].next[ch];
                if (v != -1) {
                    int vf = trie[f].next[ch];
                    trie[v].fail = vf;
                    trie[v].dict_link =
                        !trie[vf].outputs.empty() ? vf : trie[vf].dict_link;
                    q.push(v);
                }
                else {
                    trie[u].next[ch] = trie[f].next[ch];
                }
            }
        }

        // Pack transitions and flattened terminal outputs into contiguous arrays.
        const size_t state_count = trie.size();
        transitions_.resize(state_count * kAlphabet);
        states_.resize(state_count);
        outputs_.clear();

        for (size_t s = 0; s < state_count; ++s) {
            const auto& src = trie[s].next;
            int* dst = transitions_.data() + s * kAlphabet;
            for (size_t ch = 0; ch < kAlphabet; ++ch) {
                dst[ch] = src[ch];
            }

            uint32_t offset = static_cast<uint32_t>(outputs_.size());
            for (int out_state = static_cast<int>(s); out_state != -1;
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
        if (atom_count == 0 || transitions_.empty()) {
            return;
        }

        // Per-thread generation-stamped deduplication avoids memset and allocations.
        thread_local std::vector<uint32_t> seen_gen;
        thread_local uint32_t current_gen = 0;

        if (seen_gen.size() < atom_count) {
            seen_gen.resize(atom_count, 0);
        }
        if (++current_gen == 0) {
            std::fill(seen_gen.begin(), seen_gen.end(), 0);
            current_gen = 1;
        }

        const int* const trans = transitions_.data();
        const StateOutputs* const state_outs = states_.data();
        const int* const outs = outputs_.data();
        uint32_t* const seen = seen_gen.data();
        const uint32_t gen = current_gen;

        int state = 0;
        const auto* ptr = reinterpret_cast<const unsigned char*>(text.data());
        const auto* end = ptr + text.size();

        while (ptr < end) {
            // FilteredRE2 emits atoms in ASCII lowercase.
            unsigned char ch = detail::kAsciiLower[*ptr++];
            state = trans[(static_cast<size_t>(state) << 8) | ch];

            const StateOutputs info = state_outs[state];
            if (info.count != 0) {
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

private:
    struct StateOutputs {
        uint32_t offset = 0;
        uint32_t count = 0;
    };

    std::vector<int> transitions_;
    std::vector<StateOutputs> states_;
    std::vector<int> outputs_;
};
