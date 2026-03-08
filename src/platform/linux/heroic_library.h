/**
 * @file src/platform/linux/heroic_library.h
 * @brief Data structures for Heroic Games Launcher library integration.
 */
#pragma once

#include <string>
#include <vector>

namespace platf::heroic {

  /**
   * @brief Game source / runner type for Heroic games.
   */
  enum class Source {
    EPIC,  ///< Epic Games Store (via legendary)
    GOG,  ///< GOG Galaxy
    AMAZON,  ///< Amazon Games (via nile)
    SIDELOAD  ///< User-sideloaded games
  };

  /**
   * @brief Heroic game description parsed from library JSON files.
   *
   * Heroic stores game metadata in ~/.config/heroic/ with separate JSON files
   * for different sources (legendary_library.json, gog_library.json, etc.).
   */
  struct Game {
    std::string app_name;  ///< Internal app identifier (e.g. "Citadel")
    std::string title;  ///< Display name
    Source runner;  ///< Which source/runner provides this game
    std::string install_path;  ///< Installation directory
    std::string executable;  ///< Game executable path
    std::string platform;  ///< "windows" or "linux"
    bool is_installed = false;  ///< Installation state
    std::string art_cover;  ///< Cover art path/URL
    std::string art_square;  ///< Square art path/URL
    std::string uuid;  ///< Unique identifier (for GamesConfig lookup)
  };

  /**
   * @brief Per-game Wine/Proton configuration from GamesConfig.
   *
   * Heroic stores per-game Wine/Proton settings in
   * ~/.config/heroic/GamesConfig/{uuid}.json files.
   */
  struct GamesConfig {
    std::string wine_version;  ///< Wine/Proton version name
    std::string wine_prefix;  ///< WINEPREFIX path
    std::vector<std::string> env_options;  ///< Environment variables
    std::vector<std::string> wrapper_options;  ///< Wrapper commands
    bool enable_esync = false;  ///< Enable esync
    bool enable_fsync = false;  ///< Enable fsync
  };

  /**
   * @brief Parse GOG library from Heroic store cache.
   *
   * Parses the gog_library.json file from Heroic's store_cache directory.
   *
   * @param heroic_config_dir Path to Heroic config directory (e.g., ~/.config/heroic)
   * @return std::vector<Game> List of GOG games, empty on errors
   */
  std::vector<Game>
    parse_gog_games(const std::string &heroic_config_dir);

  /**
   * @brief Parse Amazon Games library from Heroic's nile_library.json.
   *
   * Parses the nile_library.json file from Heroic's store_cache directory.
   *
   * @param heroic_config_dir Path to Heroic config directory (e.g., ~/.config/heroic)
   * @return std::vector<Game> List of Amazon games, empty on errors
   */
  std::vector<Game>
    parse_amazon_games(const std::string &heroic_config_dir);

  /**
   * @brief Parse sideloaded games from Heroic's sideload_apps directory.
   *
   * Parses all JSON files in {heroic_config_dir}/sideload_apps/ and returns
   * a vector of Game structs with Source::SIDELOAD.
   *
   * @param heroic_config_dir Path to Heroic config directory (e.g., ~/.config/heroic)
   * @return std::vector<Game> List of sideloaded games, empty on errors
   */
  std::vector<Game>
    parse_sideload_games(const std::string &heroic_config_dir);

  /**
   * @brief Parse Epic Games library from Heroic's legendary_library.json.
   *
   * Parses the legendary_library.json file from Heroic's store_cache directory.
   *
   * @param heroic_config_dir Path to Heroic config directory (e.g., ~/.config/heroic)
   * @return std::vector<Game> List of Epic Games, empty on errors
   */
  std::vector<Game>
    parse_epic_games(const std::string &heroic_config_dir);

  GamesConfig
    parse_games_config(const std::string &heroic_config_dir, const std::string &uuid);

  /**
   * @brief Aggregate all games from all Heroic sources.
   *
   * Calls all individual parsers (Epic, GOG, Amazon, Sideload) and combines
   * their results. Optionally filters by source if sources_filter is provided.
   *
   * @param heroic_config_dir Path to Heroic config directory (e.g., ~/.config/heroic)
   * @param sources_filter Optional list of sources to include ("epic", "gog", "amazon", "sideload").
   *                       If empty, all sources are included.
   * @return std::vector<Game> Combined list of games from all sources
   */
  std::vector<Game>
    get_all_games(const std::string &heroic_config_dir, const std::vector<std::string> &sources_filter = {});

}  // namespace platf::heroic
