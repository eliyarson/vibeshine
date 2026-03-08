/**
 * @file src/config_heroic.h
 * @brief Heroic integration configuration.
 */
#pragma once

#include "config.h"

#include <string>
#include <unordered_map>
#include <vector>

namespace config {

  struct heroic_t {
    // Enabled flag removed; integration manager always runs (server up when plugin installed)
    bool auto_sync = true;  // enable automatic sync from Heroic
    int recent_games = 10;  // N most recent games
    // If > 0, only treat games whose last played time is within this many days
    // as "recent" for the purposes of recent-based auto-sync selection.
    int recent_max_age_days = 30;  // 0 = no age limit
    // Runtime: source names to sync (epic, gog, amazon, sideload)
    std::vector<std::string> sync_sources;
    // Persisted/meta: selected sources with id+name (for offline labeling)
    std::vector<id_name_t> sync_sources_meta;
    // Runtime: game IDs to exclude from sync
    std::vector<std::string> exclude_games;
    // Persisted/meta: excluded games with id+name (for offline labeling)
    std::vector<id_name_t> exclude_games_meta;

    // Auto-delete TTL for unplayed auto-synced apps (days). If > 0, an
    // auto-synced app that has not been launched from Heroic within this
    // many days of being added by auto-sync will be automatically removed.
    // 0 = remove immediately when it falls out of the selected set.
    int autosync_delete_after_days = 14;
    // When true, automatically remove auto-synced apps whose games become
    // uninstalled in Heroic.
    bool autosync_remove_uninstalled = true;
  };

  extern heroic_t heroic;

  // Consume Heroic-related config vars from the provided map.
  void apply_heroic(std::unordered_map<std::string, std::string> &vars);
}  // namespace config
