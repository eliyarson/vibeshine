/**
 * @file src/platform/linux/heroic_library.cpp
 * @brief JSON parsing utilities for Heroic Games Launcher library integration.
 */

#include "src/platform/linux/heroic_library.h"

#include "src/file_handler.h"
#include "src/logging.h"

#include <filesystem>
#include <nlohmann/json.hpp>
#include <pwd.h>
#include <unistd.h>
#include <unordered_set>

namespace platf::heroic {

  nlohmann::json
    parse_heroic_json(const std::string &path) {
    std::string content = file_handler::read_file(path.c_str());

    if (content.empty()) {
      return nlohmann::json::object();
    }

    try {
      return nlohmann::json::parse(content);
    } catch (const nlohmann::json::parse_error &e) {
      BOOST_LOG(warning) << "Failed to parse JSON from " << path << ": " << e.what();
      return nlohmann::json::object();
    }
  }

  std::string
    get_optional_string(const nlohmann::json &j, const std::string &key, const std::string &default_val) {
    if (!j.is_object()) {
      return default_val;
    }

    auto it = j.find(key);
    if (it == j.end() || !it->is_string()) {
      return default_val;
    }

    return it->get<std::string>();
  }

  bool
    get_optional_bool(const nlohmann::json &j, const std::string &key, bool default_val) {
    if (!j.is_object()) {
      return default_val;
    }

    auto it = j.find(key);
    if (it == j.end() || !it->is_boolean()) {
      return default_val;
    }

    return it->get<bool>();
  }

  std::vector<std::string>
    get_optional_string_array(const nlohmann::json &j, const std::string &key) {
    std::vector<std::string> result;

    if (!j.is_object()) {
      return result;
    }

    auto it = j.find(key);
    if (it == j.end() || !it->is_array()) {
      return result;
    }

    for (const auto &item : *it) {
      if (item.is_string()) {
        result.push_back(item.get<std::string>());
      }
    }

    return result;
  }

  GamesConfig
    parse_games_config(const std::string &heroic_config_dir, const std::string &uuid) {
    GamesConfig config;

    std::filesystem::path config_path = std::filesystem::path(heroic_config_dir) / "GamesConfig" / (uuid + ".json");

    if (!std::filesystem::exists(config_path)) {
      BOOST_LOG(warning) << "GamesConfig file not found: " << config_path.string();
      return config;
    }

    nlohmann::json j = parse_heroic_json(config_path.string());

    if (!j.is_object() || j.empty()) {
      BOOST_LOG(warning) << "Failed to parse GamesConfig for uuid: " << uuid;
      return config;
    }

    config.wine_version = get_optional_string(j, "wineVersion", "");
    config.wine_prefix = get_optional_string(j, "winePrefix", "");
    config.env_options = get_optional_string_array(j, "envOptions");
    config.wrapper_options = get_optional_string_array(j, "wrapperOptions");
    config.enable_esync = get_optional_bool(j, "enableEsync", false);
    config.enable_fsync = get_optional_bool(j, "enableFsync", false);

    return config;
  }

  std::string
    normalize_path(const std::string &path) {
    if (path.empty()) {
      return "";
    }

    std::string expanded_path = path;

    // Handle ~ expansion to home directory
    if (path.size() >= 1 && path[0] == '~') {
      const char *home = nullptr;

      // Try HOME environment variable first
      home = std::getenv("HOME");
      if (!home) {
        // Fallback to getpwuid
        struct passwd *pw = getpwuid(getuid());
        if (pw) {
          home = pw->pw_dir;
        }
      }

      if (home) {
        if (path.size() == 1) {
          expanded_path = home;
        } else {
          expanded_path = std::string(home) + path.substr(1);
        }
      } else {
        BOOST_LOG(warning) << "Could not expand home directory for path: " << path;
        return "";
      }
    }

    try {
      std::filesystem::path fs_path(expanded_path);

      // Make path absolute if it's relative
      if (fs_path.is_relative()) {
        fs_path = std::filesystem::absolute(fs_path);
      }

      // Resolve symlinks using canonical()
      std::filesystem::path canonical_path = std::filesystem::canonical(fs_path);

      return canonical_path.string();
    } catch (const std::filesystem::filesystem_error &e) {
      BOOST_LOG(warning) << "Failed to normalize path " << path << ": " << e.what();
      return "";
    }
  }

  std::vector<Game>
    parse_gog_games(const std::string &heroic_config_dir) {
    std::vector<Game> games;

    std::string gog_library_path = heroic_config_dir + "/store_cache/gog_library.json";
    nlohmann::json library = parse_heroic_json(gog_library_path);

    if (!library.is_object() || !library.contains("games")) {
      BOOST_LOG(warning) << "Invalid GOG library format or missing 'games' array in " << gog_library_path;
      return games;
    }

    const auto &games_array = library["games"];
    if (!games_array.is_array()) {
      BOOST_LOG(warning) << "'games' is not an array in " << gog_library_path;
      return games;
    }

    for (const auto &game_json : games_array) {
      if (!game_json.is_object()) {
        continue;
      }

      Game game;
      game.app_name = get_optional_string(game_json, "app_name", "");
      game.title = get_optional_string(game_json, "title", "");
      game.runner = Source::GOG;
      game.install_path = get_optional_string(game_json, "install_path", "");
      game.executable = get_optional_string(game_json, "executable", "");
      game.platform = get_optional_string(game_json, "platform", "windows");
      game.is_installed = get_optional_bool(game_json, "is_installed", false);
      game.art_cover = get_optional_string(game_json, "art_cover", "");
      game.art_square = get_optional_string(game_json, "art_square", "");
      game.uuid = get_optional_string(game_json, "uuid", "");

      if (!game.app_name.empty() && !game.title.empty()) {
        games.push_back(std::move(game));
      }
    }

    return games;
  }

  std::vector<Game>
    parse_amazon_games(const std::string &heroic_config_dir) {
    std::vector<Game> games;

    std::filesystem::path library_path = std::filesystem::path(heroic_config_dir) / "store_cache" / "nile_library.json";

    if (!std::filesystem::exists(library_path)) {
      return games;
    }

    nlohmann::json j = parse_heroic_json(library_path.string());

    if (!j.is_object() || j.empty()) {
      return games;
    }

    for (auto it = j.begin(); it != j.end(); ++it) {
      const auto &game_json = it.value();

      if (!game_json.is_object()) {
        continue;
      }

      Game game;
      game.app_name = get_optional_string(game_json, "id", "");
      game.title = get_optional_string(game_json, "title", "");
      game.install_path = get_optional_string(game_json, "install_path", "");
      game.executable = get_optional_string(game_json, "executable", "");
      game.is_installed = get_optional_bool(game_json, "is_installed", false);
      game.runner = Source::AMAZON;

      if (!game.app_name.empty()) {
        games.push_back(std::move(game));
      }
    }

    return games;
  }

  std::vector<Game>
    parse_epic_games(const std::string &heroic_config_dir) {
    std::vector<Game> games;

    std::filesystem::path library_path = std::filesystem::path(heroic_config_dir) / "store_cache" / "legendary_library.json";

    if (!std::filesystem::exists(library_path)) {
      return games;
    }

    nlohmann::json library = parse_heroic_json(library_path.string());

    if (!library.is_object() || library.empty()) {
      BOOST_LOG(warning) << "Invalid Epic library format in " << library_path.string();
      return games;
    }

    for (auto it = library.begin(); it != library.end(); ++it) {
      const auto &game_json = it.value();

      if (!game_json.is_object()) {
        continue;
      }

      Game game;
      game.app_name = get_optional_string(game_json, "app_name", "");
      game.title = get_optional_string(game_json, "app_title", "");
      game.runner = Source::EPIC;
      game.install_path = get_optional_string(game_json, "install_path", "");
      game.executable = get_optional_string(game_json, "executable", "");
      game.platform = get_optional_string(game_json, "platform", "windows");
      game.is_installed = get_optional_bool(game_json, "is_installed", false);

      if (game_json.contains("metadata") && game_json["metadata"].is_object()) {
        game.art_cover = get_optional_string(game_json["metadata"], "imageUrl", "");
      }

      if (!game.app_name.empty() && !game.title.empty()) {
        games.push_back(std::move(game));
      }
    }

    return games;
  }

  std::vector<Game>
    parse_sideload_games(const std::string &heroic_config_dir) {
    std::vector<Game> games;

    std::filesystem::path library_path =
      std::filesystem::path(heroic_config_dir) / "sideload_apps" / "library.json";

    if (!std::filesystem::exists(library_path)) {
      return games;
    }

    nlohmann::json j = parse_heroic_json(library_path.string());

    if (!j.is_object() || !j.contains("games") || !j["games"].is_array()) {
      return games;
    }

    for (const auto &game_json : j["games"]) {
      if (!game_json.is_object()) {
        continue;
      }

      Game game;
      game.app_name = get_optional_string(game_json, "app_name", "");
      game.title = get_optional_string(game_json, "title", "");
      game.art_cover = get_optional_string(game_json, "art_cover", "");
      game.art_square = get_optional_string(game_json, "art_square", "");
      game.is_installed = get_optional_bool(game_json, "is_installed", false);
      game.runner = Source::SIDELOAD;
      game.uuid = game.app_name;

      if (game_json.contains("install") && game_json["install"].is_object()) {
        const auto &install = game_json["install"];
        game.install_path = get_optional_string(install, "install_path", "");
        game.executable = get_optional_string(install, "executable", "");
        game.platform = get_optional_string(install, "platform", "linux");
      }

      if (!game.app_name.empty()) {
        games.push_back(std::move(game));
      }
    }

    return games;
  }

  std::vector<Game>
    get_all_games(const std::string &heroic_config_dir, const std::vector<std::string> &sources_filter) {
    std::vector<Game> all_games;
    std::unordered_set<std::string> filter_set(sources_filter.begin(), sources_filter.end());

    auto add_games_if_allowed = [&](std::vector<Game> games, const std::string &source_name) {
      if (filter_set.empty() || filter_set.count(source_name)) {
        all_games.insert(all_games.end(), games.begin(), games.end());
      }
    };

    add_games_if_allowed(parse_epic_games(heroic_config_dir), "epic");
    add_games_if_allowed(parse_gog_games(heroic_config_dir), "gog");
    add_games_if_allowed(parse_amazon_games(heroic_config_dir), "amazon");
    add_games_if_allowed(parse_sideload_games(heroic_config_dir), "sideload");

    BOOST_LOG(info) << "Heroic: loaded " << all_games.size() << " games";

    return all_games;
  }

}  // namespace platf::heroic
