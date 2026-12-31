#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "absl/strings/string_view.h"
#include "aho_corasick.hpp"
#include "re2/filtered_re2.h"
#include "re2/re2.h"

#if defined(_WIN32)
#define RE2_API __declspec(dllexport)
#else
#define RE2_API __attribute__((visibility("default")))
#endif

struct NativeFilter {
    re2::FilteredRE2 filter;
    AhoCorasick ac;
    size_t atom_count = 0;
    // True if some patterns have no usable atoms and must be checked for every text.
    bool has_unfiltered = false;

    explicit NativeFilter(int min_atom_len) : filter(min_atom_len) {}
};

extern "C" {

    RE2_API NativeFilter* re2_filter_create(int min_atom_len) {
        return new NativeFilter(min_atom_len);
    }

    RE2_API void re2_filter_destroy(NativeFilter* handle) {
        delete handle;
    }

    // Returns RE2::ErrorCode (0 = RE2::NoError) and writes the pattern ID to out_id.
    RE2_API int re2_filter_add(NativeFilter* handle,
        const uint8_t* pattern_utf8,
        size_t pattern_len,
        int case_sensitive,
        int* out_id) {
        if (!handle || !pattern_utf8 || !out_id) return -1;

        RE2::Options opts;
        opts.set_case_sensitive(case_sensitive != 0);
        opts.set_log_errors(false);

        absl::string_view pat(reinterpret_cast<const char*>(pattern_utf8),
            pattern_len);
        return static_cast<int>(handle->filter.Add(pat, opts, out_id));
    }

    RE2_API int re2_filter_compile(NativeFilter* handle) {
        if (!handle) return -1;

        std::vector<std::string> atoms;
        handle->filter.Compile(&atoms);
        handle->atom_count = atoms.size();
        handle->ac.Build(atoms);

        // With no atoms found, only patterns that don't need atoms remain candidates.
        std::vector<int> unfiltered;
        handle->filter.AllPotentials(std::vector<int>(), &unfiltered);
        handle->has_unfiltered = !unfiltered.empty();
        return 0;
    }

    // Writes up to out_capacity matched IDs and returns the total match count
    // (if greater than out_capacity, the caller can grow the buffer and retry).
    RE2_API int re2_filter_match_all(const NativeFilter* handle,
        const uint8_t* text_utf8,
        size_t text_len,
        const uint8_t* lower_utf8,  // lowercased copy of the text, used to find atoms
        size_t lower_len,
        int* out_ids,
        int out_capacity) {
        if (!handle || (!text_utf8 && text_len > 0) ||
            (!lower_utf8 && lower_len > 0)) return -1;

        thread_local std::vector<int> matched_atoms;
        thread_local std::vector<int> matched_ids;

        absl::string_view text(reinterpret_cast<const char*>(text_utf8), text_len);
        absl::string_view lower(reinterpret_cast<const char*>(lower_utf8), lower_len);
        handle->ac.FindMatchedAtoms(lower, handle->atom_count, &matched_atoms);

        if (matched_atoms.empty() && !handle->has_unfiltered) return 0;

        matched_ids.clear();
        handle->filter.AllMatches(text, matched_atoms, &matched_ids);

        int total = static_cast<int>(matched_ids.size());
        int to_copy = (total < out_capacity) ? total : out_capacity;
        for (int i = 0; i < to_copy; ++i) {
            out_ids[i] = matched_ids[i];
        }
        return total;
    }

}  // extern "C"