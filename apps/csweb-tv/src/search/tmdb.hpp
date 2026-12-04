// SPDX-License-Identifier: GPL-3.0-or-later
//
// TheMovieDB's API as CloudStream calls it (ui/search/SearchSuggestionApi.kt): the host and
// CloudStream's public key, in one place for everything that asks TMDB (search suggestions, the
// release years of poster cards, the runtime sources should have: player/expected_runtime).
#pragma once

namespace csweb::search {

inline constexpr const char *kTmdbApi = "https://api.themoviedb.org/3";
inline constexpr const char *kTmdbKey = "e6333b32409e02a4a6eba6fb7ff866bb";  // SearchSuggestionApi.TMDB_API_KEY

}  // namespace csweb::search
