/**
 * @file src/platform/linux/heroic_sync.h
 * @brief Sync selection logic for Heroic Games Launcher integration.
 */
#pragma once

#include "src/platform/linux/heroic_library.h"

#include <nlohmann/json.hpp>
#include <string>
#include <unordered_set>
#include <vector>

namespace platf::heroic::sync {

  /**
   * @brief Result of building a launch command for a Heroic game.
   */
  struct LaunchCommand {
    std::string cmd;  ///< Full command string
    std::string working_dir;  ///< Working directory
    std::vector<std::string> env;  ///< Environment variables (KEY=VALUE format)
  };

  /**
   * @brief Build a launch command for a Heroic game.
   *
   * Constructs the appropriate command to launch a game through Heroic,
   * handling Wine/Proton configuration for Windows games.
   *
   * @param game The game to build a launch command for
   * @param config Per-game Wine/Proton configuration from GamesConfig
   * @param heroic_exe Path to the Heroic executable
   * @return LaunchCommand struct with cmd, working_dir, and env
   */
  LaunchCommand
    build_launch_command(const Game &game, const GamesConfig &config, const std::string &heroic_exe);

  /**
   * @brief Select games for sync based on configuration.
   *
   * Filters games based on:
   * - exclude_games: Games in this list are excluded
   * - recent_games: If > 0, limit to N most recent games
   * - autosync_remove_uninstalled: If true, exclude uninstalled games
   *
   * @param games All games from Heroic library
   * @param config Heroic configuration
   * @return std::vector<Game> Filtered games ready for sync
   */
  std::vector<Game>
    select_games_for_sync(const std::vector<Game> &games, const config::heroic_t &config);

  /**
   * @brief Build a lowercase set of game IDs for fast exclusion lookup.
   *
   * @param ids Game IDs to include in the set
   * @return std::unordered_set<std::string> Lowercase IDs for case-insensitive matching
   */
  std::unordered_set<std::string>
    build_exclusion_set(const std::vector<std::string> &ids);

  /**
   * @brief Check if a game is in the exclusion set.
   *
   * Performs case-insensitive matching on app_name.
   *
   * @param game The game to check
   * @param exclude_set Lowercase set of excluded IDs
   * @return true if the game should be excluded
   */
  bool
    is_game_excluded(const Game &game, const std::unordered_set<std::string> &exclude_set);

  /**
   * @brief Apply Heroic game metadata to an apps.json entry.
   *
   * Copies game information to the apps.json app entry, including name,
   * heroic-id, heroic-source, heroic-uuid, and image-path from cover art.
   * Removes cmd and working-dir as Heroic will manage launch.
   *
   * @param game The game whose metadata to apply
   * @param app The apps.json entry to update
   */
  void
    apply_metadata_to_app(const Game &game, nlohmann::json &app);

  /**
   * @brief Mark an app as Heroic-managed with source info.
   *
   * Sets heroic-managed to "auto" and tracks the source in heroic-source.
   * This indicates that the game is managed by Heroic and Sunshine should
   * respect Heroic's launch behavior.
   *
   * @param app The apps.json entry to mark
   * @param source The source string (e.g., "epic", "gog", "amazon", "sideload")
   */
  void
    mark_app_as_heroic_auto(nlohmann::json &app, const std::string &source);

  /**
   * @brief Check if an app should be deleted based on TTL.
   */
  bool should_ttl_delete(const nlohmann::json &app, int delete_after_days, std::time_t now_time);

  /**
   * @brief Purge Heroic apps that are expired or uninstalled.
   * @param root The apps.json root object
   * @param uninstalled_ids Set of game IDs that are no longer installed
   * @param delete_after_days TTL in days (0 = disabled)
   * @param remove_uninstalled If true, remove uninstalled games
   * @param selected_ids Set of game IDs currently selected for sync
   * @return true if any apps were removed
   */
  bool purge_heroic_apps(nlohmann::json &root, const std::unordered_set<std::string> &uninstalled_ids, int delete_after_days, bool remove_uninstalled, const std::unordered_set<std::string> &selected_ids);

  /**
   * @brief Get current time as ISO8601 UTC string.
   */
  std::string now_iso8601_utc();

  /**
   * @brief Parse ISO8601 UTC string to time_t.
   */
  bool parse_iso8601_utc(const std::string &s, std::time_t &out);

}  // namespace platf::heroic::sync
