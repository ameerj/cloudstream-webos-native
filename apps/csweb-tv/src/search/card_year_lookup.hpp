// SPDX-License-Identifier: GPL-3.0-or-later
//
// Where a poster card's release year can be looked up when its plugin gave none, as the Fire TV fork
// of CloudStream does (ui/search/CardYearLookup.kt): the card's url often carries the id of a public
// catalog (CineStream's cards are JSON with a TMDB, IMDb or Kitsu id; Simkl's are Simkl pages), and
// each catalog answers with one small JSON document. Pure functions; search::CardYears asks.
#pragma once

#include <optional>
#include <string>

namespace csweb::search {

// The catalog entry a card url refers to (CardYearLookup.catalogKey): "tmdb:movie:603", "tmdb:tv:1396",
// "imdb:tt0133093", "kitsu:210" or "simkl:tv:2464781"; empty when the url names none.
std::string catalog_key(const std::string &url);

// The GET that answers `key`'s year: TMDB for TMDB ids, TMDB's find for IMDb ids (CloudStream's public
// TMDB key), the Kitsu API, Simkl's API. Empty for a key of another kind.
std::string catalog_url(const std::string &key);

// The year in the catalog's answer for `key`: 0 when the entry has no date (CardYearLookup.NO_YEAR),
// nullopt when the answer is not a JSON object (the lookup failed).
std::optional<int> year_from_catalog(const std::string &key, const std::string &body);

// The key of a card with no catalog id, whose own plugin is asked (its details' year): "plugin:" and
// a hash of the provider and url, short enough to keep thousands.
std::string plugin_key(const std::string &provider, const std::string &url);
inline bool is_plugin_key(const std::string &key) { return key.compare(0, 7, "plugin:") == 0; }

}  // namespace csweb::search
